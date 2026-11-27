//! Users and sessions.

use serde_json::{Value, json};
use sqlx::{FromRow, PgExecutor};

use crate::crypto::{random_token, sha256_hex};
use crate::error::ApiResult;
use crate::jwt;
use crate::state::AppState;

/// Columns for `User`; timestamps are rendered by Postgres exactly like the C API does.
#[macro_export]
macro_rules! user_columns {
    () => {
        "id, email, full_name, email_verified, plan, is_active, token_version, \
         to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at"
    };
}

#[derive(Debug, Clone, FromRow)]
pub struct User {
    pub id: i64,
    pub email: String,
    pub full_name: String,
    pub email_verified: bool,
    pub plan: String,
    pub is_active: bool,
    pub token_version: i32,
    pub created_at: String,
}

impl User {
    pub async fn load<'e>(db: impl PgExecutor<'e>, id: i64) -> sqlx::Result<Option<User>> {
        sqlx::query_as(concat!("SELECT ", user_columns!(), " FROM users WHERE id = $1"))
            .bind(id)
            .fetch_optional(db)
            .await
    }

    pub fn to_json(&self) -> Value {
        json!({
            "id": self.id,
            "email": self.email,
            "full_name": self.full_name,
            "email_verified": self.email_verified,
            "plan": self.plan,
            "created_at": self.created_at,
        })
    }
}

pub fn now_unix() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}

pub struct ClientMeta<'a> {
    pub user_agent: &'a str,
    pub ip: &'a str,
}

/// Store a new refresh token and sign an access token; returns the session JSON.
pub async fn issue_session<'e>(
    state: &AppState,
    db: impl PgExecutor<'e>,
    user: &User,
    meta: &ClientMeta<'_>,
) -> ApiResult<Value> {
    let refresh = random_token("rt_");
    let user_agent: String = meta.user_agent.chars().take(255).collect();
    sqlx::query(
        "INSERT INTO refresh_tokens(user_id, token_hash, expires_at, user_agent, ip) \
         VALUES ($1, $2, now() + make_interval(secs => $3), $4, $5)",
    )
    .bind(user.id)
    .bind(sha256_hex(&refresh))
    .bind(state.config.refresh_token_ttl as f64)
    .bind(user_agent)
    .bind(meta.ip)
    .execute(db)
    .await?;

    let ttl = state.config.access_token_ttl;
    let access = jwt::sign(
        user.id,
        user.token_version.into(),
        now_unix(),
        ttl,
        &state.config.jwt_secret,
    );
    Ok(json!({
        "access_token": access,
        "token_type": "Bearer",
        "expires_in": ttl,
        "refresh_token": refresh,
        "user": user.to_json(),
    }))
}

/// Revoke every refresh token and invalidate outstanding access tokens.
pub async fn revoke_all_sessions(conn: &mut sqlx::PgConnection, user_id: i64) -> sqlx::Result<()> {
    sqlx::query("UPDATE refresh_tokens SET revoked_at = now() WHERE user_id = $1 AND revoked_at IS NULL")
        .bind(user_id)
        .execute(&mut *conn)
        .await?;
    sqlx::query("UPDATE users SET token_version = token_version + 1 WHERE id = $1")
        .bind(user_id)
        .execute(&mut *conn)
        .await?;
    Ok(())
}
