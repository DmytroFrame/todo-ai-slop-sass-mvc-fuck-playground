//! HS256 access tokens.

use jsonwebtoken::{Algorithm, DecodingKey, EncodingKey, Header, Validation, decode, encode};
use serde::{Deserialize, Serialize};

const TOKEN_TYPE: &str = "access";
const MAX_TOKEN_LEN: usize = 4096;

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct Claims {
    /// User id, as a string.
    pub sub: String,
    /// Session id, as a string; the token is valid only while that session exists.
    pub sid: String,
    pub iat: i64,
    pub exp: i64,
    pub typ: String,
}

impl Claims {
    pub fn user_id(&self) -> Option<i64> {
        self.sub.parse().ok()
    }

    pub fn session_id(&self) -> Option<i64> {
        self.sid.parse().ok()
    }
}

pub fn sign(user_id: i64, session_id: i64, now: i64, ttl: i64, secret: &str) -> String {
    let claims = Claims {
        sub: user_id.to_string(),
        sid: session_id.to_string(),
        iat: now,
        exp: now + ttl,
        typ: TOKEN_TYPE.into(),
    };
    let key = EncodingKey::from_secret(secret.as_bytes()).expect("HS256 accepts any secret");
    encode(&Header::new(Algorithm::HS256), &claims, &key).expect("HS256 signing cannot fail")
}

/// Verifies signature, algorithm (HS256 only), expiry and token type.
pub fn verify(token: &str, secret: &str) -> Option<Claims> {
    if token.is_empty() || token.len() > MAX_TOKEN_LEN {
        return None;
    }
    let mut validation = Validation::new(Algorithm::HS256);
    validation.leeway = 0;
    validation.set_required_spec_claims(&["exp", "sub", "sid"]);
    let key = DecodingKey::from_secret(secret.as_bytes()).ok()?;
    let data = decode::<Claims>(token, &key, &validation).ok()?;
    (data.claims.typ == TOKEN_TYPE).then_some(data.claims)
}

#[cfg(test)]
mod tests {
    use super::*;
    use base64::Engine;
    use base64::engine::general_purpose::URL_SAFE_NO_PAD;

    const SECRET: &str = "0123456789abcdef0123456789abcdef";

    fn now() -> i64 {
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_secs() as i64
    }

    #[test]
    fn roundtrip() {
        let token = sign(42, 3, now(), 60, SECRET);
        let claims = verify(&token, SECRET).unwrap();
        assert_eq!((claims.user_id(), claims.session_id()), (Some(42), Some(3)));
    }

    #[test]
    fn rejects_expired_wrong_secret_and_tampered() {
        assert!(verify(&sign(1, 0, now() - 120, 60, SECRET), SECRET).is_none());
        assert!(verify(&sign(1, 0, now(), 60, SECRET), "another-secret-another-secret-xx").is_none());

        let token = sign(1, 0, now(), 60, SECRET);
        let mut parts: Vec<String> = token.split('.').map(String::from).collect();
        let forged = format!(r#"{{"sub":"2","sid":"1","iat":0,"exp":{},"typ":"access"}}"#, now() + 60);
        parts[1] = URL_SAFE_NO_PAD.encode(forged);
        assert!(verify(&parts.join("."), SECRET).is_none());
    }

    #[test]
    fn rejects_alg_none_and_garbage() {
        let header = URL_SAFE_NO_PAD.encode(r#"{"alg":"none","typ":"JWT"}"#);
        let body = URL_SAFE_NO_PAD.encode(format!(
            r#"{{"sub":"1","sid":"1","iat":0,"exp":{},"typ":"access"}}"#,
            now() + 60
        ));
        assert!(verify(&format!("{header}.{body}."), SECRET).is_none());
        for bad in ["", "a.b", "a.b.c", "a.b.c.d"] {
            assert!(verify(bad, SECRET).is_none());
        }
    }
}
