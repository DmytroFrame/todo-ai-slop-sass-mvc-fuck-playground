//! The caller's sessions (devices) and the admin views of all users and sessions.

use std::collections::HashMap;

use axum::Json;
use axum::extract::{Path, Query, State};
use axum::http::StatusCode;
use axum::response::IntoResponse;
use serde_json::{Value, json};
use sqlx::FromRow;

use crate::db::{self, TimedExt};
use crate::error::{ApiError, ApiResult};
use crate::extract::{AdminUser, SessionUser};
use crate::handlers::{like_pattern, paging, parse_id};
use crate::state::AppState;
use crate::{session, session_alive, sql_ts, user_columns};

macro_rules! session_columns {
    () => {
        concat!(
            "s.id, ",
            sql_ts!("s.created_at"),
            " AS created_at, ",
            sql_ts!("s.last_used_at"),
            " AS last_used_at, ",
            sql_ts!("@PLUS(s.last_used_at, '365 days')"),
            " AS expires_at, s.user_agent, s.ip"
        )
    };
}

#[derive(FromRow)]
struct SessionRow {
    id: i64,
    created_at: String,
    last_used_at: String,
    expires_at: String,
    user_agent: String,
    ip: String,
}

impl SessionRow {
    fn to_json(&self) -> Value {
        json!({
            "id": self.id,
            "created_at": self.created_at,
            "last_used_at": self.last_used_at,
            "expires_at": self.expires_at,
            "user_agent": self.user_agent,
            "ip": self.ip,
        })
    }
}

fn deleted(count: u64) -> axum::response::Response {
    Json(json!({ "deleted": count })).into_response()
}

/// GET /sessions
pub async fn list(State(state): State<AppState>, SessionUser(user, current): SessionUser) -> ApiResult {
    let mut conn = state.db.acquire().await?;
    session::purge_expired(&mut conn, user.id).await?;
    let rows: Vec<SessionRow> = db::query_as(concat!(
        "SELECT ",
        session_columns!(),
        " FROM sessions s WHERE s.user_id = $1 ORDER BY s.last_used_at DESC, s.id DESC"
    ))
    .bind(user.id)
    .fetch_all(&mut *conn)
    .timed()
    .await?;
    let results: Vec<Value> = rows
        .iter()
        .map(|row| {
            let mut v = row.to_json();
            v["current"] = Value::Bool(row.id == current);
            v
        })
        .collect();
    Ok(Json(json!({ "results": results })).into_response())
}

/// DELETE /sessions?keep_current=true|false
pub async fn delete_all(
    State(state): State<AppState>,
    SessionUser(user, current): SessionUser,
    Query(params): Query<HashMap<String, String>>,
) -> ApiResult {
    let keep_current = match params.get("keep_current").map(String::as_str) {
        None | Some("false") | Some("0") => false,
        Some("true") | Some("1") => true,
        Some(_) => {
            return Err(ApiError::new(
                StatusCode::BAD_REQUEST,
                "keep_current must be true or false.",
            ));
        }
    };
    let result = if keep_current {
        db::query("DELETE FROM sessions WHERE user_id = $1 AND id <> $2")
            .bind(user.id)
            .bind(current)
            .execute(&state.db)
            .timed()
            .await?
    } else {
        db::query("DELETE FROM sessions WHERE user_id = $1")
            .bind(user.id)
            .execute(&state.db)
            .timed()
            .await?
    };
    let res = deleted(result.rows_affected());
    Ok(if keep_current {
        res
    } else {
        session::with_cookie(res, None, &state.config)
    })
}

/// DELETE /sessions/current (log out)
pub async fn delete_current(State(state): State<AppState>, SessionUser(_, current): SessionUser) -> ApiResult {
    db::query("DELETE FROM sessions WHERE id = $1")
        .bind(current)
        .execute(&state.db)
        .timed()
        .await?;
    Ok(session::with_cookie(
        StatusCode::NO_CONTENT.into_response(),
        None,
        &state.config,
    ))
}

/// DELETE /sessions/{id}
pub async fn delete_one(
    State(state): State<AppState>,
    SessionUser(user, current): SessionUser,
    Path(id): Path<String>,
) -> ApiResult {
    let id = parse_id(&id)?;
    let result = db::query("DELETE FROM sessions WHERE id = $1 AND user_id = $2")
        .bind(id)
        .bind(user.id)
        .execute(&state.db)
        .timed()
        .await?;
    if result.rows_affected() == 0 {
        return Err(ApiError::not_found());
    }
    let res = StatusCode::NO_CONTENT.into_response();
    Ok(if id == current {
        session::with_cookie(res, None, &state.config)
    } else {
        res
    })
}

// ------------------------------------------------------------------- admin

fn page(count: i64, limit: i64, offset: i64, results: Vec<Value>) -> axum::response::Response {
    Json(json!({ "count": count, "limit": limit, "offset": offset, "results": results })).into_response()
}

#[derive(FromRow)]
struct AdminUserRow {
    #[sqlx(flatten)]
    user: crate::models::User,
    last_login_at: Option<String>,
    session_count: i64,
}

/// GET /admin/users?q=&limit=&offset=
pub async fn admin_users(
    State(state): State<AppState>,
    _admin: AdminUser,
    Query(params): Query<HashMap<String, String>>,
) -> ApiResult {
    let (limit, offset) = paging(&params)?;
    let pattern = like_pattern(params.get("q").map(String::as_str).unwrap_or(""));
    let count: i64 = db::query_scalar("SELECT count(*) FROM users WHERE email @ILIKE($1) OR full_name @ILIKE($1)")
        .bind(&pattern)
        .fetch_one(state.reader())
        .timed()
        .await?;
    let rows: Vec<AdminUserRow> = db::query_as(concat!(
        "SELECT ",
        user_columns!(),
        ", ",
        sql_ts!("last_login_at"),
        " AS last_login_at, (SELECT count(*) FROM sessions s WHERE s.user_id = users.id AND ",
        session_alive!("s."),
        ") AS session_count FROM users WHERE email @ILIKE($1) OR full_name @ILIKE($1) \
         ORDER BY users.created_at DESC, users.id DESC LIMIT $2 OFFSET $3"
    ))
    .bind(&pattern)
    .bind(limit)
    .bind(offset)
    .fetch_all(state.reader())
    .timed()
    .await?;
    let results = rows
        .iter()
        .map(|row| {
            let mut v = row.user.to_json();
            v["is_active"] = Value::Bool(row.user.is_active);
            v["last_login_at"] = json!(row.last_login_at);
            v["session_count"] = json!(row.session_count);
            v
        })
        .collect();
    Ok(page(count, limit, offset, results))
}

/// DELETE /admin/users/{id}/sessions
pub async fn admin_delete_user_sessions(
    State(state): State<AppState>,
    _admin: AdminUser,
    Path(id): Path<String>,
) -> ApiResult {
    let id = parse_id(&id)?;
    let exists: Option<i32> = db::query_scalar("SELECT 1 FROM users WHERE id = $1")
        .bind(id)
        .fetch_optional(&state.db)
        .timed()
        .await?;
    if exists.is_none() {
        return Err(ApiError::not_found());
    }
    let result = db::query("DELETE FROM sessions WHERE user_id = $1")
        .bind(id)
        .execute(&state.db)
        .timed()
        .await?;
    Ok(deleted(result.rows_affected()))
}

#[derive(FromRow)]
struct AdminSessionRow {
    #[sqlx(flatten)]
    session: SessionRow,
    user_id: i64,
    email: String,
}

/// GET /admin/sessions?user_id=&limit=&offset=
pub async fn admin_sessions(
    State(state): State<AppState>,
    _admin: AdminUser,
    Query(params): Query<HashMap<String, String>>,
) -> ApiResult {
    let (limit, offset) = paging(&params)?;
    let user_id: i64 = match params.get("user_id") {
        None => 0,
        Some(raw) => raw
            .parse()
            .ok()
            .filter(|v| *v > 0)
            .ok_or_else(|| ApiError::new(StatusCode::BAD_REQUEST, "user_id must be a positive integer."))?,
    };
    macro_rules! filter {
        () => {
            concat!(
                "WHERE (@INT($1) = 0 OR s.user_id = @INT($1)) AND ",
                session_alive!("s.")
            )
        };
    }
    let count: i64 = db::query_scalar(concat!("SELECT count(*) FROM sessions s ", filter!()))
        .bind(user_id)
        .fetch_one(state.reader())
        .timed()
        .await?;
    let rows: Vec<AdminSessionRow> = db::query_as(concat!(
        "SELECT ",
        session_columns!(),
        ", u.id AS user_id, u.email FROM sessions s JOIN users u ON u.id = s.user_id ",
        filter!(),
        " ORDER BY s.last_used_at DESC, s.id DESC LIMIT $2 OFFSET $3"
    ))
    .bind(user_id)
    .bind(limit)
    .bind(offset)
    .fetch_all(state.reader())
    .timed()
    .await?;
    let results = rows
        .iter()
        .map(|row| {
            let mut v = row.session.to_json();
            v["user"] = json!({ "id": row.user_id, "email": row.email });
            v
        })
        .collect();
    Ok(page(count, limit, offset, results))
}

/// DELETE /admin/sessions/{id}
pub async fn admin_delete_session(
    State(state): State<AppState>,
    _admin: AdminUser,
    Path(id): Path<String>,
) -> ApiResult {
    let result = db::query("DELETE FROM sessions WHERE id = $1")
        .bind(parse_id(&id)?)
        .execute(&state.db)
        .timed()
        .await?;
    if result.rows_affected() == 0 {
        return Err(ApiError::not_found());
    }
    Ok(StatusCode::NO_CONTENT.into_response())
}
