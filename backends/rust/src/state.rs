use std::sync::Arc;

use crate::config::Config;
use crate::crypto::Argon2Settings;
use crate::mailer::Mailer;
use crate::ratelimit::RateLimiter;

#[derive(Clone)]
pub struct AppState(Arc<Inner>);

pub struct Inner {
    pub db: crate::db::Db,
    pub config: Config,
    pub mailer: Mailer,
    pub limiter: RateLimiter,
    /// Bounds concurrent Argon2 runs: each allocates the configured memory.
    hash_slots: tokio::sync::Semaphore,
}

impl AppState {
    pub fn new(db: crate::db::Db, config: Config, mailer: Mailer) -> Self {
        AppState(Arc::new(Inner {
            db,
            hash_slots: tokio::sync::Semaphore::new(config.hash_concurrency),
            config,
            mailer,
            limiter: RateLimiter::default(),
        }))
    }

    pub fn argon2(&self) -> Argon2Settings {
        Argon2Settings {
            memory_kib: self.config.argon2_memory_kib,
            iterations: self.config.argon2_iterations,
            parallelism: self.config.argon2_parallelism,
        }
    }

    /// Hash on the blocking pool so Argon2 never stalls the async workers.
    pub async fn hash_password(&self, password: &str) -> String {
        let (password, settings) = (password.to_owned(), self.argon2());
        // Timed around the await: includes waiting for a hash slot and a blocking thread.
        let started = std::time::Instant::now();
        let _slot = self.hash_slots.acquire().await.expect("hash semaphore closed");
        let hash = tokio::task::spawn_blocking(move || crate::crypto::hash_password(&password, settings))
            .await
            .expect("hashing task panicked");
        crate::db::add_hash_time(started.elapsed().as_secs_f64());
        hash
    }

    /// Verify against `encoded`, or against a dummy hash when `None` (timing-safe login).
    pub async fn verify_password(&self, password: &str, encoded: Option<&str>) -> crate::crypto::Verification {
        let settings = self.argon2();
        let (password, encoded) = (password.to_owned(), encoded.map(str::to_owned));
        let started = std::time::Instant::now();
        let _slot = self.hash_slots.acquire().await.expect("hash semaphore closed");
        let result = tokio::task::spawn_blocking(move || {
            let hash = encoded
                .as_deref()
                .unwrap_or_else(|| crate::crypto::dummy_hash(settings));
            crate::crypto::verify_password(&password, hash, settings)
        })
        .await
        .expect("verification task panicked");
        crate::db::add_hash_time(started.elapsed().as_secs_f64());
        result
    }
}

impl std::ops::Deref for AppState {
    type Target = Inner;
    fn deref(&self) -> &Inner {
        &self.0
    }
}
