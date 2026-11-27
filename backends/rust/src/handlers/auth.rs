//! Signup, login, refresh/logout, email verification and password reset.

use axum::Json;
use axum::extract::State;
use axum::http::{StatusCode, header};
use axum::response::IntoResponse;
use serde_json::json;
use sqlx::PgConnection;

use crate::crypto::{random_token, sha256_hex};
use crate::error::{ApiError, ApiResult, is_unique_violation};
use crate::extract::{Client, JsonBody, SessionUser};
use crate::models::{User, issue_session, revoke_all_sessions};
use crate::session::SessionMode;
use crate::state::AppState;
use crate::{user_columns, validate};

const PURPOSE_VERIFY: &str = "verify_email";
const PURPOSE_RESET: &str = "password_reset";
const VERIFY_TTL: f64 = 3.0 * 24.0 * 3600.0;
const RESET_TTL: f64 = 3600.0;
const EMAIL_COOLDOWN: f64 = 60.0;

async fn create_email_token(conn: &mut PgConnection, user_id: i64, purpose: &str, ttl: f64) -> sqlx::Result<String> {
    let raw = random_token("");
    sqlx::query(
        "INSERT INTO email_tokens(user_id, purpose, token_hash, expires_at) \
         VALUES ($1, $2, $3, now() + make_interval(secs => $4))",
    )
    .bind(user_id)
    .bind(purpose)
    .bind(sha256_hex(&raw))
    .bind(ttl)
    .execute(conn)
    .await?;
    Ok(raw)
}

/// Seconds until another email of this purpose may be sent (0 = now).
async fn email_cooldown_left(conn: &mut PgConnection, user_id: i64, purpose: &str) -> sqlx::Result<i64> {
    let left: Option<i32> = sqlx::query_scalar(
        "SELECT CEIL(EXTRACT(EPOCH FROM (MAX(created_at) + make_interval(secs => $3) - now())))::int \
         FROM email_tokens WHERE user_id = $1 AND purpose = $2",
    )
    .bind(user_id)
    .bind(purpose)
    .bind(EMAIL_COOLDOWN)
    .fetch_one(conn)
    .await?;
    Ok(left.unwrap_or(0).max(0).into())
}

async fn send_verification_email(state: &AppState, conn: &mut PgConnection, user: &User) -> sqlx::Result<()> {
    let token = create_email_token(conn, user.id, PURPOSE_VERIFY, VERIFY_TTL).await?;
    let site = state.mailer.site_name();
    let body = format!(
        "Hi,\r\n\r\nThanks for signing up for {site}! Please confirm your email address:\r\n\r\n\
         {}/verify-email?token={token}\r\n\r\n\
         If you didn't create an account, you can ignore this email.\r\n\r\n— The {site} team",
        state.config.app_url
    );
    state
        .mailer
        .send(&user.email, format!("Confirm your email for {site}"), body);
    Ok(())
}

/// POST /auth/signup {email, password, full_name?}
pub async fn signup(State(state): State<AppState>, client: Client, mode: SessionMode, body: JsonBody) -> ApiResult {
    body.allow(&["email", "password", "full_name"])?;
    let email_raw = body.required_str("email")?;
    let password = body.required_str("password")?;
    let full_name = body.str("full_name")?.unwrap_or("");

    let email = validate::email(email_raw).map_err(|e| ApiError::field("email", e))?;
    validate::password(password, Some(&email)).map_err(|e| ApiError::field("password", e))?;
    if full_name.chars().count() > 150 {
        return Err(ApiError::field(
            "full_name",
            "Ensure this field has at most 150 characters.",
        ));
    }

    let hash = state.hash_password(password).await;
    let mut conn = state.db.acquire().await?;
    let user: User = match sqlx::query_as(concat!(
        "INSERT INTO users(email, password_hash, full_name) VALUES ($1, $2, $3) RETURNING ",
        user_columns!()
    ))
    .bind(&email)
    .bind(&hash)
    .bind(full_name)
    .fetch_one(&mut *conn)
    .await
    {
        Ok(user) => user,
        Err(e) if is_unique_violation(&e) => {
            return Err(ApiError::field("email", "An account with this email already exists.")
                .with_status(StatusCode::CONFLICT));
        }
        Err(e) => return Err(e.into()),
    };

    send_verification_email(&state, &mut conn, &user).await?;
    let session = issue_session(&state, &mut *conn, &user, &client.meta()).await?;
    Ok(mode.respond(StatusCode::CREATED, session, &state.config))
}

/// POST /auth/login {email, password}
pub async fn login(State(state): State<AppState>, client: Client, mode: SessionMode, body: JsonBody) -> ApiResult {
    body.allow(&["email", "password"])?;
    let email = body.required_str("email")?.trim().to_lowercase();
    let password = body.required_str("password")?;

    let row: Option<(i64, String)> = sqlx::query_as("SELECT id, password_hash FROM users WHERE email = $1")
        .bind(&email)
        .fetch_optional(&state.db)
        .await?;
    // Always run the hash so response time doesn't reveal whether the email exists.
    let check = state
        .verify_password(password, row.as_ref().map(|(_, h)| h.as_str()))
        .await;
    let user = match row {
        Some((id, _)) if check.valid => User::load(&state.db, id).await?.filter(|u| u.is_active),
        _ => None,
    };
    let Some(user) = user else {
        return Err(ApiError::new(StatusCode::UNAUTHORIZED, "Invalid email or password."));
    };

    if check.needs_rehash {
        let hash = state.hash_password(password).await;
        sqlx::query("UPDATE users SET password_hash = $2 WHERE id = $1")
            .bind(user.id)
            .bind(hash)
            .execute(&state.db)
            .await?;
    }
    sqlx::query("UPDATE users SET last_login_at = now() WHERE id = $1")
        .bind(user.id)
        .execute(&state.db)
        .await?;
    let session = issue_session(&state, &state.db, &user, &client.meta()).await?;
    Ok(mode.respond(StatusCode::OK, session, &state.config))
}

/// POST /auth/refresh {refresh_token}: rotate the refresh token.
pub async fn refresh(State(state): State<AppState>, client: Client, mode: SessionMode, body: JsonBody) -> ApiResult {
    body.allow(&["refresh_token"])?;
    let hash = sha256_hex(&mode.refresh_token(&body)?);
    // A dead session cookie is expired in the browser too.
    let invalid = || {
        mode.clear_on(
            ApiError::new(StatusCode::UNAUTHORIZED, "Invalid refresh token."),
            &state.config,
        )
    };

    let mut tx = state.db.begin().await?;
    let row: Option<(i64, i64, bool, bool)> = sqlx::query_as(
        "SELECT id, user_id, revoked_at IS NOT NULL, expires_at < now() \
         FROM refresh_tokens WHERE token_hash = $1 FOR UPDATE",
    )
    .bind(&hash)
    .fetch_optional(&mut *tx)
    .await?;
    let Some((token_id, user_id, revoked, expired)) = row else {
        return Err(invalid());
    };

    if revoked {
        // A rotated token was replayed: assume theft and end every session of this user.
        tracing::warn!("refresh token reuse detected for user {user_id}, revoking all sessions");
        revoke_all_sessions(&mut tx, user_id).await?;
        tx.commit().await?;
        return Err(invalid());
    }
    let user = match User::load(&mut *tx, user_id).await? {
        Some(u) if u.is_active && !expired => u,
        _ => return Err(invalid()),
    };

    sqlx::query("UPDATE refresh_tokens SET revoked_at = now() WHERE id = $1")
        .bind(token_id)
        .execute(&mut *tx)
        .await?;
    let session = issue_session(&state, &mut *tx, &user, &client.meta()).await?;
    tx.commit().await?;
    Ok(mode.respond(StatusCode::OK, session, &state.config))
}

/// POST /auth/logout {refresh_token}
pub async fn logout(State(state): State<AppState>, mode: SessionMode, body: JsonBody) -> ApiResult {
    body.allow(&["refresh_token"])?;
    let hash = sha256_hex(&mode.refresh_token(&body)?);
    sqlx::query("UPDATE refresh_tokens SET revoked_at = now() WHERE token_hash = $1 AND revoked_at IS NULL")
        .bind(hash)
        .execute(&state.db)
        .await?;
    Ok(mode.clear(StatusCode::NO_CONTENT.into_response(), &state.config))
}

/// POST /auth/logout-all: revoke every refresh token and outstanding access token.
pub async fn logout_all(State(state): State<AppState>, SessionUser(user): SessionUser, mode: SessionMode) -> ApiResult {
    let mut tx = state.db.begin().await?;
    revoke_all_sessions(&mut tx, user.id).await?;
    tx.commit().await?;
    Ok(mode.clear(StatusCode::NO_CONTENT.into_response(), &state.config))
}

/// Mark a one-time email token used; returns its user id if it was valid.
async fn consume_email_token(conn: &mut PgConnection, raw: &str, purpose: &str) -> sqlx::Result<Option<i64>> {
    sqlx::query_scalar(
        "UPDATE email_tokens SET used_at = now() \
         WHERE token_hash = $1 AND purpose = $2 AND used_at IS NULL AND expires_at > now() \
         RETURNING user_id",
    )
    .bind(sha256_hex(raw))
    .bind(purpose)
    .fetch_optional(conn)
    .await
}

fn invalid_link() -> ApiError {
    ApiError::code(
        StatusCode::BAD_REQUEST,
        "invalid_token",
        "This link is invalid or has expired.",
    )
}

/// POST /auth/verify-email {token}
pub async fn verify_email(State(state): State<AppState>, body: JsonBody) -> ApiResult {
    body.allow(&["token"])?;
    let token = body.required_str("token")?;
    let mut conn = state.db.acquire().await?;
    let Some(user_id) = consume_email_token(&mut conn, token, PURPOSE_VERIFY).await? else {
        return Err(invalid_link());
    };
    let user: User = sqlx::query_as(concat!(
        "UPDATE users SET email_verified = TRUE WHERE id = $1 RETURNING ",
        user_columns!()
    ))
    .bind(user_id)
    .fetch_one(&mut *conn)
    .await?;
    Ok(Json(json!({ "user": user.to_json() })).into_response())
}

/// POST /auth/resend-verification
pub async fn resend_verification(State(state): State<AppState>, SessionUser(user): SessionUser) -> ApiResult {
    if user.email_verified {
        return Err(ApiError::code(
            StatusCode::BAD_REQUEST,
            "already_verified",
            "Your email is already confirmed.",
        ));
    }
    let mut conn = state.db.acquire().await?;
    let left = email_cooldown_left(&mut conn, user.id, PURPOSE_VERIFY).await?;
    if left > 0 {
        return Err(ApiError::new(
            StatusCode::TOO_MANY_REQUESTS,
            "Please wait before requesting another email.",
        )
        .with_header(header::RETRY_AFTER, &left.to_string()));
    }
    send_verification_email(&state, &mut conn, &user).await?;
    Ok((
        StatusCode::ACCEPTED,
        Json(json!({ "detail": "Verification email sent." })),
    )
        .into_response())
}

/// POST /auth/password-reset {email}: always 202, never reveals whether the account exists.
pub async fn password_reset(State(state): State<AppState>, body: JsonBody) -> ApiResult {
    body.allow(&["email"])?;
    let email = body.required_str("email")?.trim().to_lowercase();

    let mut conn = state.db.acquire().await?;
    let user: Option<(i64, String, bool)> = sqlx::query_as("SELECT id, email, is_active FROM users WHERE email = $1")
        .bind(&email)
        .fetch_optional(&mut *conn)
        .await?;
    if let Some((id, address, true)) = user
        && email_cooldown_left(&mut conn, id, PURPOSE_RESET).await? == 0
    {
        let token = create_email_token(&mut conn, id, PURPOSE_RESET, RESET_TTL).await?;
        let site = state.mailer.site_name();
        let body = format!(
            "Hi,\r\n\r\nSomeone requested a password reset for your {site} account.\r\n\
                 To choose a new password, open this link (valid for 1 hour):\r\n\r\n\
                 {}/reset-password?token={token}\r\n\r\n\
                 If it wasn't you, just ignore this email.\r\n\r\n— The {site} team",
            state.config.app_url
        );
        state.mailer.send(&address, format!("Reset your {site} password"), body);
    }
    let detail = "If an account exists for that email, a reset link is on its way.";
    Ok((StatusCode::ACCEPTED, Json(json!({ "detail": detail }))).into_response())
}

/// POST /auth/password-reset/confirm {token, new_password}
pub async fn password_reset_confirm(State(state): State<AppState>, body: JsonBody) -> ApiResult {
    body.allow(&["token", "new_password"])?;
    let token = body.required_str("token")?;
    let new_password = body.required_str("new_password")?;

    // Everything below happens in one transaction: an invalid new password rolls
    // back the token consumption, so the same link can be retried.
    let mut tx = state.db.begin().await?;
    let Some(user_id) = consume_email_token(&mut tx, token, PURPOSE_RESET).await? else {
        return Err(invalid_link());
    };
    let Some(user) = User::load(&mut *tx, user_id).await? else {
        return Err(invalid_link());
    };
    validate::password(new_password, Some(&user.email)).map_err(|e| ApiError::field("new_password", e))?;

    let hash = state.hash_password(new_password).await;
    // The reset link proves mailbox ownership, so the email counts as verified.
    sqlx::query("UPDATE users SET password_hash = $2, email_verified = TRUE WHERE id = $1")
        .bind(user_id)
        .bind(hash)
        .execute(&mut *tx)
        .await?;
    sqlx::query("UPDATE email_tokens SET used_at = now() WHERE user_id = $1 AND purpose = $2 AND used_at IS NULL")
        .bind(user_id)
        .bind(PURPOSE_RESET)
        .execute(&mut *tx)
        .await?;
    revoke_all_sessions(&mut tx, user_id).await?;
    tx.commit().await?;
    Ok(StatusCode::NO_CONTENT.into_response())
}
