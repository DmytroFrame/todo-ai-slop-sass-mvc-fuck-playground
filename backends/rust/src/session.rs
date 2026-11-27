//! Sessions (spec/README.md §1): one `sessions` row per signed-in device; the
//! refresh token travels only in an httpOnly SameSite=Strict cookie that browsers
//! send to POST /api/v1/auth/refresh and nowhere else.

use axum::http::{HeaderMap, HeaderValue, header};
use axum::response::Response;
use serde_json::{Value, json};

use crate::config::Config;
use crate::crypto::{random_token, sha256_hex};
use crate::db::{self, TimedExt};
use crate::extract::Client;
use crate::jwt;
use crate::models::{User, now_unix};

const COOKIE_NAME: &str = "taskly_refresh";
const COOKIE_PATH: &str = "/api/v1/auth/refresh";
const COOKIE_MAX_AGE: i64 = 365 * 24 * 3600;

/// SQL condition "this session is still alive" for a table alias prefix (`""` or `"s."`).
#[macro_export]
macro_rules! session_alive {
    ($prefix:literal) => {
        concat!($prefix, "last_used_at > @AGO('365 days')")
    };
}

/// `Set-Cookie` for the refresh token; `None` expires it.
pub fn cookie(token: Option<&str>, config: &Config) -> HeaderValue {
    let secure = if config.cookie_secure { "; Secure" } else { "" };
    let (value, max_age) = match token {
        Some(t) => (t, COOKIE_MAX_AGE),
        None => ("", 0),
    };
    HeaderValue::from_str(&format!(
        "{COOKIE_NAME}={value}; Path={COOKIE_PATH}; Max-Age={max_age}; HttpOnly; SameSite=Strict{secure}"
    ))
    .expect("cookie values are header-safe")
}

/// Attach the refresh cookie (or its expiry) to a response.
pub fn with_cookie(mut res: Response, token: Option<&str>, config: &Config) -> Response {
    res.headers_mut().append(header::SET_COOKIE, cookie(token, config));
    res
}

/// The refresh token from the request's cookies.
pub fn cookie_value(headers: &HeaderMap) -> Option<String> {
    headers
        .get_all(header::COOKIE)
        .iter()
        .filter_map(|v| v.to_str().ok())
        .flat_map(|v| v.split(';'))
        .filter_map(|pair| pair.trim().split_once('='))
        .find(|(name, value)| *name == COOKIE_NAME && !value.is_empty())
        .map(|(_, value)| value.to_owned())
}

/// `{access_token, token_type, expires_in, session_id}`.
pub fn access_json(user_id: i64, session_id: i64, config: &Config) -> Value {
    let ttl = config.access_token_ttl;
    json!({
        "access_token": jwt::sign(user_id, session_id, now_unix(), ttl, &config.jwt_secret),
        "token_type": "Bearer",
        "expires_in": ttl,
        "session_id": session_id,
    })
}

pub fn user_agent(client: &Client) -> String {
    client.user_agent.chars().take(255).collect()
}

pub async fn purge_expired(conn: &mut db::Conn, user_id: i64) -> sqlx::Result<()> {
    db::query(concat!(
        "DELETE FROM sessions WHERE user_id = $1 AND NOT (",
        session_alive!(""),
        ")"
    ))
    .bind(user_id)
    .execute(conn)
    .timed()
    .await
    .map(|_| ())
}

/// Create a session (login/signup). Returns the response JSON and the refresh token for the cookie.
pub async fn start(
    conn: &mut db::Conn,
    user: &User,
    client: &Client,
    config: &Config,
) -> sqlx::Result<(Value, String)> {
    purge_expired(conn, user.id).await?;
    let refresh = random_token("rt_");
    let session_id: i64 = db::query_scalar(
        "INSERT INTO sessions (user_id, refresh_token_hash, user_agent, ip) VALUES ($1, $2, $3, $4) RETURNING id",
    )
    .bind(user.id)
    .bind(sha256_hex(&refresh))
    .bind(user_agent(client))
    .bind(&client.ip)
    .fetch_one(&mut *conn)
    .timed()
    .await?;
    let mut body = access_json(user.id, session_id, config);
    body["user"] = user.to_json();
    Ok((body, refresh))
}
