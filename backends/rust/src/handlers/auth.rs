//! Signup, login, session refresh, email verification and password reset.

use axum::Json;
use axum::extract::State;
use axum::http::{HeaderMap, StatusCode, header};
use axum::response::IntoResponse;
use serde_json::json;

use crate::crypto::{random_token, sha256_hex};
use crate::db::{self, Flag, TimedExt};
use crate::error::{ApiError, ApiResult, is_unique_violation};
use crate::extract::{Client, JsonBody, SessionUser};
use crate::models::User;
use crate::state::AppState;
use crate::{session, session_alive, user_columns, validate};

const PURPOSE_VERIFY: &str = "verify_email";
const PURPOSE_RESET: &str = "password_reset";
const VERIFY_TTL: i64 = 3 * 24 * 3600;
const RESET_TTL: i64 = 3600;

async fn create_email_token(conn: &mut db::Conn, user_id: i64, purpose: &str, ttl: i64) -> sqlx::Result<String> {
    let raw = random_token("");
    db::query(
        "INSERT INTO email_tokens(user_id, purpose, token_hash, expires_at) \
         VALUES ($1, $2, $3, @IN_SECS($4))",
    )
    .bind(user_id)
    .bind(purpose)
    .bind(sha256_hex(&raw))
    .bind(ttl)
    .execute(conn)
    .timed()
    .await?;
    Ok(raw)
}

/// Seconds until another email of this purpose may be sent (0 = now).
async fn email_cooldown_left(conn: &mut db::Conn, user_id: i64, purpose: &str) -> sqlx::Result<i64> {
    let left: Option<i32> = db::query_scalar(
        "SELECT @SECS_UNTIL(@PLUS(MAX(created_at), '60 seconds')) \
         FROM email_tokens WHERE user_id = $1 AND purpose = $2",
    )
    .bind(user_id)
    .bind(purpose)
    .fetch_one(conn)
    .timed()
    .await?;
    Ok(left.unwrap_or(0).max(0).into())
}

async fn send_verification_email(state: &AppState, conn: &mut db::Conn, user: &User) -> sqlx::Result<()> {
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
pub async fn signup(State(state): State<AppState>, client: Client, body: JsonBody) -> ApiResult {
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
    let user: User = match db::query_as(concat!(
        "INSERT INTO users(email, password_hash, full_name) VALUES ($1, $2, $3) RETURNING ",
        user_columns!()
    ))
    .bind(&email)
    .bind(&hash)
    .bind(full_name)
    .fetch_one(&mut *conn)
    .timed()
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
    let (body, refresh) = session::start(&mut conn, &user, &client, &state.config).await?;
    let res = (StatusCode::CREATED, Json(body)).into_response();
    Ok(session::with_cookie(res, Some(&refresh), &state.config))
}

/// POST /auth/login {email, password}
pub async fn login(State(state): State<AppState>, client: Client, body: JsonBody) -> ApiResult {
    body.allow(&["email", "password"])?;
    let email = body.required_str("email")?.trim().to_lowercase();
    let password = body.required_str("password")?;

    let row: Option<(i64, String)> = db::query_as("SELECT id, password_hash FROM users WHERE email = $1")
        .bind(&email)
        .fetch_optional(&state.db)
        .timed()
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
        db::query("UPDATE users SET password_hash = $2 WHERE id = $1")
            .bind(user.id)
            .bind(hash)
            .execute(&state.db)
            .timed()
            .await?;
    }
    db::query("UPDATE users SET last_login_at = @NOW WHERE id = $1")
        .bind(user.id)
        .execute(&state.db)
        .timed()
        .await?;
    let mut conn = state.db.acquire().await?;
    let (body, refresh) = session::start(&mut conn, &user, &client, &state.config).await?;
    Ok(session::with_cookie(
        Json(body).into_response(),
        Some(&refresh),
        &state.config,
    ))
}

fn refresh_rejected(state: &AppState) -> ApiError {
    // Make the browser drop a dead cookie.
    let cookie = session::cookie(None, &state.config);
    ApiError::new(StatusCode::UNAUTHORIZED, "Invalid or expired session.")
        .with_header(header::SET_COOKIE, cookie.to_str().unwrap_or_default())
}

/// POST /auth/refresh (cookie only): rotate the session's refresh token.
/// Presenting the previous token again means it was copied: the session ends.
pub async fn refresh(State(state): State<AppState>, client: Client, headers: HeaderMap, body: JsonBody) -> ApiResult {
    let csrf = headers
        .get("x-requested-with")
        .and_then(|v| v.to_str().ok())
        .unwrap_or("");
    if csrf.is_empty() {
        return Err(ApiError::code(
            StatusCode::FORBIDDEN,
            "csrf_check_failed",
            "Missing X-Requested-With header.",
        ));
    }
    body.allow(&[])?;
    let Some(token) = session::cookie_value(&headers) else {
        return Err(refresh_rejected(&state));
    };
    let hash = sha256_hex(&token);

    let mut tx = db::begin(&state.db).await?;
    let row: Option<(i64, i64, Flag)> = db::query_as(concat!(
        "SELECT s.id, s.user_id, (",
        session_alive!("s."),
        ") AND u.is_active FROM sessions s JOIN users u ON u.id = s.user_id \
         WHERE s.refresh_token_hash = $1 @FOR_UPDATE_OF(s)"
    ))
    .bind(&hash)
    .fetch_optional(&mut *tx)
    .timed()
    .await?;

    let Some((session_id, user_id, Flag(alive))) = row else {
        // Not the current token. If it is the previous one, the token was copied.
        let replayed: Option<(i64, i64)> =
            db::query_as("DELETE FROM sessions WHERE previous_refresh_token_hash = $1 RETURNING id, user_id")
                .bind(&hash)
                .fetch_optional(&mut *tx)
                .timed()
                .await?;
        tx.commit().await?;
        if let Some((sid, uid)) = replayed {
            tracing::warn!("refresh token replay for user {uid}: ended session {sid}");
        }
        return Err(refresh_rejected(&state));
    };
    if !alive {
        db::query("DELETE FROM sessions WHERE id = $1")
            .bind(session_id)
            .execute(&mut *tx)
            .timed()
            .await?;
        tx.commit().await?;
        return Err(refresh_rejected(&state));
    }

    let fresh = random_token("rt_");
    db::query(
        "UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, refresh_token_hash = $2, \
         last_used_at = @NOW, user_agent = $3, ip = $4 WHERE id = $1",
    )
    .bind(session_id)
    .bind(sha256_hex(&fresh))
    .bind(session::user_agent(&client))
    .bind(&client.ip)
    .execute(&mut *tx)
    .timed()
    .await?;
    tx.commit().await?;
    let body = session::access_json(user_id, session_id, &state.config);
    Ok(session::with_cookie(
        Json(body).into_response(),
        Some(&fresh),
        &state.config,
    ))
}

/// Mark a one-time email token used; returns its user id if it was valid.
async fn consume_email_token(conn: &mut db::Conn, raw: &str, purpose: &str) -> sqlx::Result<Option<i64>> {
    db::query_scalar(
        "UPDATE email_tokens SET used_at = @NOW \
         WHERE token_hash = $1 AND purpose = $2 AND used_at IS NULL AND expires_at > @NOW \
         RETURNING user_id",
    )
    .bind(sha256_hex(raw))
    .bind(purpose)
    .fetch_optional(conn)
    .timed()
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
    let user: User = db::query_as(concat!(
        "UPDATE users SET email_verified = TRUE WHERE id = $1 RETURNING ",
        user_columns!()
    ))
    .bind(user_id)
    .fetch_one(&mut *conn)
    .timed()
    .await?;
    Ok(Json(json!({ "user": user.to_json() })).into_response())
}

/// POST /auth/resend-verification
pub async fn resend_verification(State(state): State<AppState>, SessionUser(user, _): SessionUser) -> ApiResult {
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
    let user: Option<(i64, String, Flag)> = db::query_as("SELECT id, email, is_active FROM users WHERE email = $1")
        .bind(&email)
        .fetch_optional(&mut *conn)
        .timed()
        .await?;
    if let Some((id, address, Flag(true))) = user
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
    let mut tx = db::begin(&state.db).await?;
    let Some(user_id) = consume_email_token(&mut tx, token, PURPOSE_RESET).await? else {
        return Err(invalid_link());
    };
    let Some(user) = User::load(&mut *tx, user_id).await? else {
        return Err(invalid_link());
    };
    validate::password(new_password, Some(&user.email)).map_err(|e| ApiError::field("new_password", e))?;

    let hash = state.hash_password(new_password).await;
    // The reset link proves mailbox ownership, so the email counts as verified.
    db::query("UPDATE users SET password_hash = $2, email_verified = TRUE WHERE id = $1")
        .bind(user_id)
        .bind(hash)
        .execute(&mut *tx)
        .timed()
        .await?;
    db::query("UPDATE email_tokens SET used_at = @NOW WHERE user_id = $1 AND purpose = $2 AND used_at IS NULL")
        .bind(user_id)
        .bind(PURPOSE_RESET)
        .execute(&mut *tx)
        .timed()
        .await?;
    // Whoever knew the old password may be signed in somewhere: end every session.
    db::query("DELETE FROM sessions WHERE user_id = $1")
        .bind(user_id)
        .execute(&mut *tx)
        .timed()
        .await?;
    tx.commit().await?;
    Ok(session::with_cookie(
        StatusCode::NO_CONTENT.into_response(),
        None,
        &state.config,
    ))
}
