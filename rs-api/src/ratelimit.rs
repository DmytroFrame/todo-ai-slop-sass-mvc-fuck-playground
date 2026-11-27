//! In-process fixed-window rate limiter (per key, per minute).
//! State is per process: with several replicas, move it to Redis or Postgres.

use std::collections::HashMap;
use std::sync::Mutex;

const WINDOW: i64 = 60;
const MAX_KEYS: usize = 100_000;

#[derive(Default)]
pub struct RateLimiter {
    windows: Mutex<HashMap<String, (i64, u32)>>,
}

impl RateLimiter {
    /// `Ok(())` if allowed, otherwise `Err(retry_after_seconds)`.
    pub fn check(&self, key: &str, limit: u32, now: i64) -> Result<(), i64> {
        if limit == 0 {
            return Ok(());
        }
        let window = now - now.rem_euclid(WINDOW);
        let mut map = self.windows.lock().unwrap_or_else(|e| e.into_inner());
        if map.len() >= MAX_KEYS {
            map.retain(|_, (start, _)| *start == window);
        }
        let entry = map.entry(key.to_owned()).or_insert((window, 0));
        if entry.0 != window {
            *entry = (window, 0);
        }
        if entry.1 >= limit {
            return Err(window + WINDOW - now);
        }
        entry.1 += 1;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fixed_window() {
        let rl = RateLimiter::default();
        for _ in 0..3 {
            assert!(rl.check("a", 3, 120).is_ok());
        }
        assert_eq!(rl.check("a", 3, 130), Err(50));
        assert!(rl.check("b", 3, 130).is_ok());
        assert!(rl.check("a", 3, 180).is_ok());
        assert!(rl.check("a", 0, 180).is_ok());
    }
}
