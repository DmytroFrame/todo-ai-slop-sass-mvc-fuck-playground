//! Browser sessions (cookie mode), identical to the C API.
//!
//! A client opts in with the header `X-Session-Mode: cookie`. The refresh token
//! then travels only in an httpOnly, SameSite=Strict cookie scoped to the auth
//! endpoints. Browsers can't send that header cross-site without a CORS preflight,
//! so it doubles as CSRF protection. Without the header the cookie is ignored.

use std::convert::Infallible;

use axum::Json;
use axum::extract::FromRequestParts;
use axum::http::request::Parts;
use axum::http::{HeaderValue, StatusCode, header};
use axum::response::{IntoResponse, Response};
use serde_json::Value;

use crate::config::Config;
use crate::error::{ApiError, ApiResult};
use crate::extract::JsonBody;
use crate::state::AppState;

const COOKIE_NAME: &str = "taskly_refresh";
const COOKIE_PATH: &str = "/api/v1/auth";

pub struct SessionMode {
    pub cookie: bool,
    cookie_value: Option<String>,
}

impl FromRequestParts<AppState> for SessionMode {
    type Rejection = Infallible;

    async fn from_request_parts(parts: &mut Parts, _state: &AppState) -> Result<Self, Infallible> {
        let cookie = parts
            .headers
            .get("x-session-mode")
            .and_then(|v| v.to_str().ok())
            .is_some_and(|v| v.eq_ignore_ascii_case("cookie"));
        let cookie_value = cookie
            .then(|| {
                parts
                    .headers
                    .get_all(header::COOKIE)
                    .iter()
                    .filter_map(|v| v.to_str().ok())
                    .flat_map(|v| v.split(';'))
                    .filter_map(|pair| pair.trim().split_once('='))
                    .find(|(name, value)| *name == COOKIE_NAME && !value.is_empty())
                    .map(|(_, value)| value.to_owned())
            })
            .flatten();
        Ok(SessionMode { cookie, cookie_value })
    }
}

fn cookie_header(value: &str, max_age: i64, config: &Config) -> String {
    let secure = if config.cookie_secure { "; Secure" } else { "" };
    format!("{COOKIE_NAME}={value}; Path={COOKIE_PATH}; Max-Age={max_age}; HttpOnly; SameSite=Strict{secure}")
}

impl SessionMode {
    /// Refresh token from the body or, in cookie mode, from the cookie.
    pub fn refresh_token(&self, body: &JsonBody) -> ApiResult<String> {
        if let Some(token) = body.str("refresh_token")? {
            return Ok(token.to_owned());
        }
        if !self.cookie {
            return Err(ApiError::field("refresh_token", "This field is required."));
        }
        self.cookie_value
            .clone()
            .ok_or_else(|| ApiError::new(StatusCode::UNAUTHORIZED, "Invalid refresh token."))
    }

    /// Respond with a session; in cookie mode the refresh token moves into the cookie.
    pub fn respond(&self, status: StatusCode, mut session: Value, config: &Config) -> Response {
        let refresh = match (self.cookie, session.as_object_mut()) {
            (true, Some(map)) => map.remove("refresh_token"),
            _ => None,
        };
        let mut res = (status, Json(session)).into_response();
        if let Some(Value::String(token)) = refresh {
            let cookie = cookie_header(&token, config.refresh_token_ttl, config);
            if let Ok(v) = HeaderValue::from_str(&cookie) {
                res.headers_mut().append(header::SET_COOKIE, v);
            }
        }
        res
    }

    /// Expire the cookie on `res` (cookie mode only).
    pub fn clear(&self, mut res: Response, config: &Config) -> Response {
        if self.cookie
            && let Ok(v) = HeaderValue::from_str(&cookie_header("", 0, config))
        {
            res.headers_mut().append(header::SET_COOKIE, v);
        }
        res
    }

    /// Same as `clear`, for error responses.
    pub fn clear_on(&self, err: ApiError, config: &Config) -> ApiError {
        if self.cookie {
            err.with_header(header::SET_COOKIE, &cookie_header("", 0, config))
        } else {
            err
        }
    }
}
