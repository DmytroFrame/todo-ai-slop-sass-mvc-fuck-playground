use std::sync::Arc;
use std::sync::atomic::{AtomicI64, Ordering};

use crate::config::Config;
use crate::crypto::Argon2Settings;
use crate::mailer::Mailer;
use crate::ratelimit::RateLimiter;

const WRITE_SLOTS: usize = 65536;

fn now_secs() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| d.as_secs() as i64)
}

#[derive(Clone)]
pub struct AppState(Arc<Inner>);

pub struct Inner {
    /// The primary: every write, and reads that must see them.
    pub db: crate::db::Db,
    /// Replicas (DATABASE_READ_URL), when configured.
    pub read_db: Option<crate::db::Db>,
    pub config: Config,
    pub mailer: Mailer,
    pub limiter: RateLimiter,
    /// Bounds concurrent Argon2 runs: each allocates the configured memory.
    hash_slots: tokio::sync::Semaphore,
    /// Unix time of each user's last write, by id modulo the length (see `reader_for`).
    last_write: Box<[AtomicI64]>,
}

impl AppState {
    pub fn new(db: crate::db::Db, read_db: Option<crate::db::Db>, config: Config, mailer: Mailer) -> Self {
        AppState(Arc::new(Inner {
            db,
            read_db,
            last_write: (0..WRITE_SLOTS).map(|_| AtomicI64::new(0)).collect(),
            hash_slots: tokio::sync::Semaphore::new(config.hash_concurrency),
            config,
            mailer,
            limiter: RateLimiter::default(),
        }))
    }

    /// Where a read for this user goes: a replica, unless the user wrote in the last
    /// READ_AFTER_WRITE_SECONDS (read-your-writes). Users share slots; a collision only
    /// sends another user's reads to the primary too.
    pub fn reader_for(&self, user_id: i64) -> &crate::db::Db {
        let slot = &self.last_write[user_id.rem_euclid(WRITE_SLOTS as i64) as usize];
        match &self.read_db {
            Some(replica) if now_secs() - slot.load(Ordering::Relaxed) >= self.config.read_after_write_secs => replica,
            _ => &self.db,
        }
    }

    /// Reads that need no particular user's writes (admin listings).
    pub fn reader(&self) -> &crate::db::Db {
        self.read_db.as_ref().unwrap_or(&self.db)
    }

    pub fn note_write(&self, user_id: i64) {
        self.last_write[user_id.rem_euclid(WRITE_SLOTS as i64) as usize].store(now_secs(), Ordering::Relaxed);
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
