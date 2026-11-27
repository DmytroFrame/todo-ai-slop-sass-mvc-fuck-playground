//! Random tokens, SHA-256 digests and password hashing.
//!
//! New passwords use Argon2id. Django/C-style `pbkdf2_sha256$...` hashes are
//! still accepted at login and transparently upgraded to Argon2id.

use std::sync::OnceLock;

use argon2::password_hash::phc::PasswordHash;
use argon2::password_hash::{PasswordHasher, PasswordVerifier};
use argon2::{Algorithm, Argon2, Params, Version};
use base64::Engine;
use base64::engine::general_purpose::{STANDARD, URL_SAFE_NO_PAD};
use sha2::{Digest, Sha256};
use subtle::ConstantTimeEq;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Argon2Settings {
    pub memory_kib: u32,
    pub iterations: u32,
    pub parallelism: u32,
}

/// `prefix` + base64url(32 random bytes), e.g. `rt_…`, `tk_…`.
pub fn random_token(prefix: &str) -> String {
    let bytes: [u8; 32] = rand::random();
    format!("{prefix}{}", URL_SAFE_NO_PAD.encode(bytes))
}

pub fn sha256_hex(input: &str) -> String {
    hex::encode(Sha256::digest(input.as_bytes()))
}

fn argon2(settings: Argon2Settings) -> Argon2<'static> {
    let params = Params::new(settings.memory_kib, settings.iterations, settings.parallelism, None)
        .expect("argon2 params are validated by config");
    Argon2::new(Algorithm::Argon2id, Version::V0x13, params)
}

/// CPU-heavy: call from `spawn_blocking`.
pub fn hash_password(password: &str, settings: Argon2Settings) -> String {
    argon2(settings)
        .hash_password(password.as_bytes())
        .expect("argon2 hashing with valid params cannot fail")
        .to_string()
}

#[derive(Debug, PartialEq, Eq)]
pub struct Verification {
    pub valid: bool,
    pub needs_rehash: bool,
}

/// CPU-heavy: call from `spawn_blocking`.
pub fn verify_password(password: &str, encoded: &str, settings: Argon2Settings) -> Verification {
    if encoded.starts_with("pbkdf2_sha256$") {
        return Verification {
            valid: verify_pbkdf2(password, encoded),
            needs_rehash: true,
        };
    }
    let Ok(parsed) = PasswordHash::new(encoded) else {
        return Verification {
            valid: false,
            needs_rehash: false,
        };
    };
    let valid = Argon2::default().verify_password(password.as_bytes(), &parsed).is_ok();
    let needs_rehash = match Params::try_from(&parsed) {
        Ok(p) => {
            p.m_cost() != settings.memory_kib || p.t_cost() != settings.iterations || p.p_cost() != settings.parallelism
        }
        Err(_) => true,
    };
    Verification { valid, needs_rehash }
}

/// Django's `pbkdf2_sha256$<iterations>$<salt>$<base64 hash>`.
fn verify_pbkdf2(password: &str, encoded: &str) -> bool {
    let parts: Vec<&str> = encoded.split('$').collect();
    let [_, iterations, salt, expected] = parts.as_slice() else {
        return false;
    };
    let Ok(iterations) = iterations.parse::<u32>() else {
        return false;
    };
    if iterations == 0 || iterations > 100_000_000 {
        return false;
    }
    let Ok(expected) = STANDARD.decode(expected) else {
        return false;
    };
    let mut derived = [0u8; 32];
    pbkdf2::pbkdf2_hmac::<Sha256>(password.as_bytes(), salt.as_bytes(), iterations, &mut derived);
    expected.len() == derived.len() && bool::from(derived.ct_eq(&expected))
}

/// A real hash of a throwaway password: verifying against it keeps login timing
/// the same whether or not the email exists.
pub fn dummy_hash(settings: Argon2Settings) -> &'static str {
    static DUMMY: OnceLock<String> = OnceLock::new();
    DUMMY.get_or_init(|| hash_password("not-a-real-password", settings))
}

#[cfg(test)]
mod tests {
    use super::*;

    const FAST: Argon2Settings = Argon2Settings {
        memory_kib: 64,
        iterations: 1,
        parallelism: 1,
    };

    #[test]
    fn argon2_roundtrip() {
        let hash = hash_password("s3cret-pass", FAST);
        assert!(hash.starts_with("$argon2id$"));
        assert_eq!(
            verify_password("s3cret-pass", &hash, FAST),
            Verification {
                valid: true,
                needs_rehash: false
            }
        );
        assert!(!verify_password("s3cret-pasS", &hash, FAST).valid);
        let stronger = Argon2Settings {
            memory_kib: 128,
            ..FAST
        };
        assert!(verify_password("s3cret-pass", &hash, stronger).needs_rehash);
    }

    #[test]
    fn matches_the_openssl_reference_vector() {
        // From `openssl kdf … ARGON2ID` (password "password", salt "somesaltsomesalt");
        // the C backend checks the same vector, so the backends' hashes are interchangeable.
        let reference =
            "$argon2id$v=19$m=19456,t=2,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV+9ZxztmHFTdb7J0WQsnj2V8bZaqyPptE";
        let spec = Argon2Settings {
            memory_kib: 19456,
            iterations: 2,
            parallelism: 1,
        };
        assert_eq!(
            verify_password("password", reference, spec),
            Verification {
                valid: true,
                needs_rehash: false
            }
        );
        assert!(!verify_password("Password", reference, spec).valid);
    }

    #[test]
    fn accepts_django_pbkdf2_hashes() {
        // Generated by Django's PBKDF2PasswordHasher.
        let django = "pbkdf2_sha256$1000$fixedsalt123$YbusbZu8NpGqRFJAQDmlZLfWEDrLPIZul0i4KoCxvqk=";
        assert_eq!(
            verify_password("correct horse battery", django, FAST),
            Verification {
                valid: true,
                needs_rehash: true
            }
        );
        assert!(!verify_password("wrong", django, FAST).valid);
    }

    #[test]
    fn rejects_garbage_hashes() {
        for bad in [
            "",
            "garbage",
            "md5$1$a$b",
            "pbkdf2_sha256$0$s$h",
            "pbkdf2_sha256$x$s$h",
            "$argon2id$nope",
        ] {
            assert!(!verify_password("x", bad, FAST).valid, "{bad}");
        }
    }

    #[test]
    fn tokens_and_digests() {
        let a = random_token("tk_");
        assert!(a.starts_with("tk_") && a.len() == 3 + 43);
        assert_ne!(a, random_token("tk_"));
        assert_eq!(
            sha256_hex("abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
    }
}
