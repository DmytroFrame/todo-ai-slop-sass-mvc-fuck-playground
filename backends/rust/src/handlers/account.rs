//! Health, plans, profile, password, plan switching, API tokens, account deletion.
//! Account endpoints require a JWT; personal API tokens can't manage the account.

use axum::Json;
use axum::extract::{Path, State};
use axum::http::StatusCode;
use axum::response::{IntoResponse, Response};
use serde_json::{Value, json};
use sqlx::FromRow;

use crate::crypto::{random_token, sha256_hex};
use crate::db::{self, TimedExt};
use crate::error::{ApiError, ApiResult};
use crate::extract::{JsonBody, SessionUser};
use crate::models::User;
use crate::state::AppState;
use crate::{plans, user_columns, validate};
use crate::{session, session_alive};

pub async fn healthz(State(state): State<AppState>) -> Response {
    let ok = db::query("SELECT 1").execute(&state.db).timed().await.is_ok();
    let status = if ok {
        StatusCode::OK
    } else {
        StatusCode::SERVICE_UNAVAILABLE
    };
    let body = json!({
        "status": if ok { "ok" } else { "degraded" },
        "database": if ok { "ok" } else { "unavailable" },
    });
    (status, Json(body)).into_response()
}

pub async fn plans() -> Json<Value> {
    Json(json!({ "plans": plans::PLANS.iter().map(plans::Plan::to_json).collect::<Vec<_>>() }))
}

async fn me_json(db: &crate::db::Db, user: &User) -> ApiResult<Value> {
    let (todos, tokens, sessions): (i64, i64, i64) = db::query_as(concat!(
        "SELECT (SELECT count(*) FROM todos WHERE owner_id = $1), \
                (SELECT count(*) FROM api_tokens WHERE user_id = $1), \
                (SELECT count(*) FROM sessions WHERE user_id = $1 AND ",
        session_alive!(""),
        ")"
    ))
    .bind(user.id)
    .fetch_one(db)
    .timed()
    .await?;
    let mut body = user.to_json();
    body["subscription"] = plans::get(&user.plan).to_json();
    body["usage"] = json!({ "todos": todos, "api_tokens": tokens, "sessions": sessions });
    Ok(body)
}

async fn check_password(state: &AppState, user_id: i64, password: &str) -> ApiResult<bool> {
    let hash: Option<String> = db::query_scalar("SELECT password_hash FROM users WHERE id = $1")
        .bind(user_id)
        .fetch_optional(&state.db)
        .timed()
        .await?;
    Ok(match hash {
        Some(h) => state.verify_password(password, Some(&h)).await.valid,
        None => false,
    })
}

/// GET /me
pub async fn me(State(state): State<AppState>, SessionUser(user, _): SessionUser) -> ApiResult {
    Ok(Json(me_json(state.reader_for(user.id), &user).await?).into_response())
}

/// PATCH /me {full_name}
pub async fn me_update(State(state): State<AppState>, SessionUser(user, _): SessionUser, body: JsonBody) -> ApiResult {
    body.allow(&["full_name"])?;
    let user = match body.str("full_name")? {
        None => user,
        Some(name) if name.chars().count() > 150 => {
            return Err(ApiError::field(
                "full_name",
                "Ensure this field has at most 150 characters.",
            ));
        }
        Some(name) => {
            db::query_as(concat!(
                "UPDATE users SET full_name = $2 WHERE id = $1 RETURNING ",
                user_columns!()
            ))
            .bind(user.id)
            .bind(name)
            .fetch_one(&state.db)
            .timed()
            .await?
        }
    };
    Ok(Json(me_json(&state.db, &user).await?).into_response())
}

/// POST /me/password {current_password, new_password}: returns a fresh session.
pub async fn me_password(
    State(state): State<AppState>,
    SessionUser(user, current_session): SessionUser,
    body: JsonBody,
) -> ApiResult {
    body.allow(&["current_password", "new_password", "sign_out_other_sessions"])?;
    let current = body.required_str("current_password")?;
    let new_password = body.required_str("new_password")?;
    let sign_out = match body.get("sign_out_other_sessions") {
        None | Some(Value::Null) => false,
        Some(Value::Bool(b)) => *b,
        Some(_) => return Err(ApiError::field("sign_out_other_sessions", "Must be a boolean.")),
    };
    if !check_password(&state, user.id, current).await? {
        return Err(ApiError::field("current_password", "Incorrect password."));
    }
    validate::password(new_password, Some(&user.email)).map_err(|e| ApiError::field("new_password", e))?;

    // The current session stays signed in; other sessions end only when asked.
    let hash = state.hash_password(new_password).await;
    let mut tx = db::begin(&state.db).await?;
    db::query("UPDATE users SET password_hash = $2 WHERE id = $1")
        .bind(user.id)
        .bind(hash)
        .execute(&mut *tx)
        .timed()
        .await?;
    let signed_out = if sign_out {
        db::query("DELETE FROM sessions WHERE user_id = $1 AND id <> $2")
            .bind(user.id)
            .bind(current_session)
            .execute(&mut *tx)
            .timed()
            .await?
            .rows_affected()
    } else {
        0
    };
    tx.commit().await?;
    Ok(Json(json!({ "signed_out_sessions": signed_out })).into_response())
}

/// DELETE /me {password}
pub async fn me_delete(State(state): State<AppState>, SessionUser(user, _): SessionUser, body: JsonBody) -> ApiResult {
    body.allow(&["password"])?;
    let password = body.required_str("password")?;
    if !check_password(&state, user.id, password).await? {
        return Err(ApiError::field("password", "Incorrect password."));
    }
    db::query("DELETE FROM users WHERE id = $1")
        .bind(user.id)
        .execute(&state.db)
        .timed()
        .await?;
    Ok(session::with_cookie(
        StatusCode::NO_CONTENT.into_response(),
        None,
        &state.config,
    ))
}

/// PUT /me/plan {plan} — manual switch until a payment provider is wired in.
pub async fn me_plan(State(state): State<AppState>, SessionUser(user, _): SessionUser, body: JsonBody) -> ApiResult {
    body.allow(&["plan"])?;
    let code = body.required_str("plan")?;
    if plans::find(code).is_none() {
        return Err(ApiError::field("plan", "Unknown plan."));
    }
    let updated: User = db::query_as(concat!(
        "UPDATE users SET plan = $2 WHERE id = $1 RETURNING ",
        user_columns!()
    ))
    .bind(user.id)
    .bind(code)
    .fetch_one(&state.db)
    .timed()
    .await?;
    Ok(Json(me_json(&state.db, &updated).await?).into_response())
}

macro_rules! token_columns {
    () => {
        "id, name, key_prefix, \
         @TS(created_at) AS created_at, @TS(last_used_at) AS last_used_at"
    };
}

#[derive(FromRow)]
struct TokenRow {
    id: i64,
    name: String,
    key_prefix: String,
    created_at: String,
    last_used_at: Option<String>,
}

impl TokenRow {
    fn to_json(&self) -> Value {
        json!({
            "id": self.id,
            "name": self.name,
            "prefix": self.key_prefix,
            "created_at": self.created_at,
            "last_used_at": self.last_used_at,
        })
    }
}

/// GET /me/tokens
pub async fn tokens_list(State(state): State<AppState>, SessionUser(user, _): SessionUser) -> ApiResult {
    let rows: Vec<TokenRow> = db::query_as(concat!(
        "SELECT ",
        token_columns!(),
        " FROM api_tokens WHERE user_id = $1 ORDER BY created_at DESC, id DESC"
    ))
    .bind(user.id)
    .fetch_all(state.reader_for(user.id))
    .timed()
    .await?;
    Ok(Json(json!({ "results": rows.iter().map(TokenRow::to_json).collect::<Vec<_>>() })).into_response())
}

/// POST /me/tokens {name}: the raw key is returned once and never stored.
pub async fn tokens_create(
    State(state): State<AppState>,
    SessionUser(user, _): SessionUser,
    body: JsonBody,
) -> ApiResult {
    body.allow(&["name"])?;
    let name = body.required_str("name")?.trim();
    if name.is_empty() || name.chars().count() > 100 {
        return Err(ApiError::field("name", "Name must be 1-100 characters."));
    }
    let plan = plans::get(&user.plan);

    let mut tx = db::begin(&state.db).await?;
    // Lock the user row so concurrent requests can't exceed the plan limit.
    db::query("SELECT 1 FROM users WHERE id = $1 @FOR_UPDATE")
        .bind(user.id)
        .execute(&mut *tx)
        .timed()
        .await?;
    let count: i64 = db::query_scalar("SELECT count(*) FROM api_tokens WHERE user_id = $1")
        .bind(user.id)
        .fetch_one(&mut *tx)
        .timed()
        .await?;
    if count >= plan.max_api_tokens {
        let message = format!(
            "Your {} plan allows up to {} API token(s). Upgrade for more.",
            plan.name, plan.max_api_tokens
        );
        return Err(ApiError::code(StatusCode::FORBIDDEN, "plan_limit_reached", &message));
    }

    let raw = random_token("tk_");
    let row: TokenRow = db::query_as(concat!(
        "INSERT INTO api_tokens(user_id, name, key_hash, key_prefix) VALUES ($1, $2, $3, $4) RETURNING ",
        token_columns!()
    ))
    .bind(user.id)
    .bind(name)
    .bind(sha256_hex(&raw))
    .bind(&raw[..10])
    .fetch_one(&mut *tx)
    .timed()
    .await?;
    tx.commit().await?;

    let mut body = row.to_json();
    body["key"] = Value::String(raw);
    Ok((StatusCode::CREATED, Json(body)).into_response())
}

/// DELETE /me/tokens/{id}
pub async fn tokens_delete(
    State(state): State<AppState>,
    SessionUser(user, _): SessionUser,
    Path(id): Path<String>,
) -> ApiResult {
    let id: i64 = id.parse().ok().filter(|v| *v > 0).ok_or_else(ApiError::not_found)?;
    let result = db::query("DELETE FROM api_tokens WHERE id = $1 AND user_id = $2")
        .bind(id)
        .bind(user.id)
        .execute(&state.db)
        .timed()
        .await?;
    if result.rows_affected() == 1 {
        Ok(StatusCode::NO_CONTENT.into_response())
    } else {
        Err(ApiError::not_found())
    }
}
