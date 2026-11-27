//! Request extractors: strict JSON bodies, client metadata and authentication.

use std::net::SocketAddr;

use axum::body::Bytes;
use axum::extract::{ConnectInfo, FromRequest, FromRequestParts, Request};
use axum::http::request::Parts;
use axum::http::{StatusCode, header};
use serde_json::{Map, Value};

use crate::crypto::sha256_hex;
use crate::error::{ApiError, ApiResult};
use crate::jwt;
use crate::models::User;
use crate::state::AppState;

/// A JSON object body. An empty body counts as `{}`.
pub struct JsonBody(pub Map<String, Value>);

impl<S: Send + Sync> FromRequest<S> for JsonBody {
    type Rejection = ApiError;

    async fn from_request(req: Request, state: &S) -> Result<Self, ApiError> {
        let content_type = req
            .headers()
            .get(header::CONTENT_TYPE)
            .and_then(|v| v.to_str().ok())
            .unwrap_or("")
            .to_owned();
        let bytes = Bytes::from_request(req, state).await.map_err(|rejection| {
            if rejection.status() == StatusCode::PAYLOAD_TOO_LARGE {
                ApiError::new(StatusCode::PAYLOAD_TOO_LARGE, "Request body too large.")
            } else {
                ApiError::new(StatusCode::BAD_REQUEST, "Could not read request body.")
            }
        })?;
        if bytes.is_empty() {
            return Ok(JsonBody(Map::new()));
        }
        if !content_type.starts_with("application/json") {
            return Err(ApiError::new(
                StatusCode::UNSUPPORTED_MEDIA_TYPE,
                "Content-Type must be application/json.",
            ));
        }
        match serde_json::from_slice::<Value>(&bytes) {
            Ok(Value::Object(map)) => Ok(JsonBody(map)),
            Ok(_) => Err(ApiError::new(
                StatusCode::BAD_REQUEST,
                "Request body must be a JSON object.",
            )),
            Err(_) => Err(ApiError::new(
                StatusCode::BAD_REQUEST,
                "Request body must be valid JSON.",
            )),
        }
    }
}

impl JsonBody {
    /// Reject keys that are not in `allowed`.
    pub fn allow(&self, allowed: &[&str]) -> ApiResult<()> {
        let unknown: Vec<Value> = self
            .0
            .keys()
            .filter(|k| !allowed.contains(&k.as_str()))
            .map(|k| Value::String(k.clone()))
            .collect();
        if unknown.is_empty() {
            Ok(())
        } else {
            Err(ApiError::new(StatusCode::BAD_REQUEST, "Unknown fields.").with_extra("fields", Value::Array(unknown)))
        }
    }

    pub fn get(&self, key: &str) -> Option<&Value> {
        self.0.get(key)
    }

    /// A string field; `None` when absent or null.
    pub fn str(&self, key: &str) -> ApiResult<Option<&str>> {
        match self.0.get(key) {
            None | Some(Value::Null) => Ok(None),
            Some(Value::String(s)) if s.contains('\0') => Err(ApiError::field(key, "Null characters are not allowed.")),
            Some(Value::String(s)) => Ok(Some(s)),
            Some(_) => Err(ApiError::field(key, "Must be a string.")),
        }
    }

    pub fn required_str(&self, key: &str) -> ApiResult<&str> {
        self.str(key)?
            .ok_or_else(|| ApiError::field(key, "This field is required."))
    }
}

/// Client IP (honours `X-Forwarded-For` when TRUST_PROXY is on) and User-Agent.
pub struct Client {
    pub ip: String,
    pub user_agent: String,
}

pub fn client_ip(
    parts_headers: &axum::http::HeaderMap,
    extensions: &axum::http::Extensions,
    trust_proxy: bool,
) -> String {
    if trust_proxy
        && let Some(first) = parts_headers
            .get("x-forwarded-for")
            .and_then(|v| v.to_str().ok())
            .and_then(|v| v.split(',').next())
            .map(str::trim)
            .filter(|v| !v.is_empty() && v.len() < 64)
    {
        return first.to_owned();
    }
    extensions
        .get::<ConnectInfo<SocketAddr>>()
        .map(|ConnectInfo(addr)| addr.ip().to_string())
        .unwrap_or_else(|| "unknown".into())
}

impl FromRequestParts<AppState> for Client {
    type Rejection = std::convert::Infallible;

    async fn from_request_parts(parts: &mut Parts, state: &AppState) -> Result<Self, Self::Rejection> {
        Ok(Client {
            ip: client_ip(&parts.headers, &parts.extensions, state.config.trust_proxy),
            user_agent: parts
                .headers
                .get(header::USER_AGENT)
                .and_then(|v| v.to_str().ok())
                .unwrap_or("")
                .to_owned(),
        })
    }
}

impl Client {
    pub fn meta(&self) -> crate::models::ClientMeta<'_> {
        crate::models::ClientMeta {
            user_agent: &self.user_agent,
            ip: &self.ip,
        }
    }
}

fn bearer(parts: &Parts) -> Option<&str> {
    let value = parts.headers.get(header::AUTHORIZATION)?.to_str().ok()?;
    let (scheme, token) = value.split_once(' ')?;
    let token = token.trim();
    (scheme.eq_ignore_ascii_case("bearer") && !token.is_empty()).then_some(token)
}

async fn user_from_jwt(state: &AppState, token: &str) -> ApiResult<Option<User>> {
    let Some(claims) = jwt::verify(token, &state.config.jwt_secret) else {
        return Ok(None);
    };
    let Some(id) = claims.user_id() else { return Ok(None) };
    let user = User::load(&state.db, id).await?;
    // Password changes and logout-all bump token_version, killing old access tokens.
    Ok(user.filter(|u| i64::from(u.token_version) == claims.tv))
}

async fn user_from_api_token(state: &AppState, token: &str) -> ApiResult<Option<User>> {
    let user_id: Option<i64> =
        sqlx::query_scalar("UPDATE api_tokens SET last_used_at = now() WHERE key_hash = $1 RETURNING user_id")
            .bind(sha256_hex(token))
            .fetch_optional(&state.db)
            .await?;
    match user_id {
        Some(id) => Ok(User::load(&state.db, id).await?),
        None => Ok(None),
    }
}

async fn authenticate(parts: &Parts, state: &AppState, allow_api_tokens: bool) -> ApiResult<User> {
    const INVALID: &str = "Invalid or missing access token.";
    let Some(token) = bearer(parts) else {
        return Err(ApiError::unauthorized(INVALID));
    };
    let user = match (token.starts_with("tk_"), allow_api_tokens) {
        (true, true) => user_from_api_token(state, token).await?,
        (true, false) => None,
        (false, _) => user_from_jwt(state, token).await?,
    };
    user.filter(|u| u.is_active)
        .ok_or_else(|| ApiError::unauthorized(INVALID))
}

/// Account endpoints: JWT access token only.
pub struct SessionUser(pub User);

impl FromRequestParts<AppState> for SessionUser {
    type Rejection = ApiError;

    async fn from_request_parts(parts: &mut Parts, state: &AppState) -> Result<Self, ApiError> {
        authenticate(parts, state, false).await.map(SessionUser)
    }
}

/// Todo endpoints: JWT or personal API token, and a confirmed email.
pub struct VerifiedUser(pub User);

impl FromRequestParts<AppState> for VerifiedUser {
    type Rejection = ApiError;

    async fn from_request_parts(parts: &mut Parts, state: &AppState) -> Result<Self, ApiError> {
        let user = authenticate(parts, state, true).await?;
        if !user.email_verified {
            return Err(ApiError::code(
                StatusCode::FORBIDDEN,
                "email_not_verified",
                "Confirm your email address first.",
            ));
        }
        Ok(VerifiedUser(user))
    }
}
