//! Todo CRUD. JWT or personal API token; requires a verified email.

use axum::Json;
use axum::extract::{Path, Query, State};
use axum::http::StatusCode;
use axum::response::{IntoResponse, Response};
use serde_json::{Value, json};
use sqlx::FromRow;
use std::collections::HashMap;

use crate::db::{self, Flag, TimedExt};
use crate::error::{ApiError, ApiResult, FieldErrors};
use crate::extract::{JsonBody, VerifiedUser};
use crate::handlers::{like_pattern, paging, parse_id};
use crate::state::AppState;
use crate::validate;
use crate::{plans, sql_ts};

const MAX_TITLE: usize = 200;
const MAX_NOTES: usize = 10_000;
const WRITABLE_FIELDS: &[&str] = &["title", "notes", "priority", "due_date", "is_done"];
const PRIORITY_NAMES: [&str; 3] = ["low", "medium", "high"];

macro_rules! todo_columns {
    () => {
        concat!(
            "id, title, notes, priority, @DATE_TEXT(due_date) AS due_date, is_done, ",
            sql_ts!("completed_at"),
            " AS completed_at, ",
            sql_ts!("created_at"),
            " AS created_at, ",
            sql_ts!("updated_at"),
            " AS updated_at"
        )
    };
}

/// Same ordering as the Django and C apps.
// Qualified: the selected text aliases must not be sorted on.
const TODO_ORDER: &str =
    "ORDER BY todos.is_done, todos.priority DESC, todos.due_date ASC NULLS LAST, todos.created_at DESC, todos.id DESC";

#[derive(FromRow)]
struct TodoRow {
    id: i64,
    title: String,
    notes: String,
    #[sqlx(try_from = "i64")]
    priority: i16,
    due_date: Option<String>,
    #[sqlx(try_from = "Flag")]
    is_done: bool,
    completed_at: Option<String>,
    created_at: String,
    updated_at: String,
}

impl TodoRow {
    fn to_json(&self) -> Value {
        json!({
            "id": self.id,
            "title": self.title,
            "notes": self.notes,
            "priority": PRIORITY_NAMES.get((self.priority - 1) as usize).copied().unwrap_or("medium"),
            "due_date": self.due_date,
            "is_done": self.is_done,
            "completed_at": self.completed_at,
            "created_at": self.created_at,
            "updated_at": self.updated_at,
        })
    }
}

struct TodoInput {
    title: String,
    notes: String,
    priority: i16,
    due_date: Option<String>,
    is_done: bool,
}

impl TodoInput {
    fn from_row(row: &TodoRow) -> Self {
        TodoInput {
            title: row.title.clone(),
            notes: row.notes.clone(),
            priority: row.priority,
            due_date: row.due_date.clone(),
            is_done: row.is_done,
        }
    }

    /// Overlay fields present in `body` and validate the result, collecting all errors.
    fn apply(&mut self, body: &JsonBody) -> ApiResult<()> {
        let mut errors = FieldErrors::default();

        match body.get("title") {
            None => {}
            Some(Value::String(s)) if !s.contains('\0') => self.title = s.clone(),
            Some(_) => errors.add("title", "Must be a string."),
        }
        if !errors.has("title") {
            if self.title.trim().is_empty() {
                errors.add("title", "This field is required.");
            } else if self.title.chars().count() > MAX_TITLE {
                errors.add("title", "Ensure this field has at most 200 characters.");
            }
        }

        match body.get("notes") {
            None => {}
            Some(Value::Null) => self.notes.clear(),
            Some(Value::String(s)) if s.contains('\0') => errors.add("notes", "Must be a string."),
            Some(Value::String(s)) if s.chars().count() > MAX_NOTES => errors.add("notes", "Notes are too long."),
            Some(Value::String(s)) => self.notes = s.clone(),
            Some(_) => errors.add("notes", "Must be a string."),
        }

        if let Some(value) = body.get("priority") {
            let found = value
                .as_str()
                .and_then(|s| PRIORITY_NAMES.iter().position(|p| p.eq_ignore_ascii_case(s)));
            match found {
                Some(i) => self.priority = i as i16 + 1,
                None => errors.add("priority", "Use low, medium or high."),
            }
        }

        match body.get("due_date") {
            None => {}
            Some(Value::Null) => self.due_date = None,
            Some(Value::String(s)) if validate::date(s) => self.due_date = Some(s.clone()),
            Some(_) => errors.add("due_date", "Enter a valid date (YYYY-MM-DD)."),
        }

        match body.get("is_done") {
            None => {}
            Some(Value::Bool(b)) => self.is_done = *b,
            Some(_) => errors.add("is_done", "Must be a boolean."),
        }

        errors.into_result()
    }
}

/// Status filter → SQL condition (constant strings only, never user input).
fn status_condition(status: Option<&str>) -> Option<&'static str> {
    match status.unwrap_or("all") {
        "all" => Some("TRUE"),
        "active" => Some("NOT is_done"),
        "done" => Some("is_done"),
        "overdue" => Some("NOT is_done AND due_date < CURRENT_DATE"),
        _ => None,
    }
}

/// GET /todos?status=&q=&limit=&offset=
pub async fn list(
    State(state): State<AppState>,
    VerifiedUser(user): VerifiedUser,
    Query(params): Query<HashMap<String, String>>,
) -> ApiResult {
    let Some(condition) = status_condition(params.get("status").map(String::as_str)) else {
        return Err(ApiError::new(StatusCode::BAD_REQUEST, "Invalid status filter.")
            .with_extra("allowed", json!(["all", "active", "done", "overdue"])));
    };
    let (limit, offset) = paging(&params)?;
    let pattern = like_pattern(params.get("q").map(String::as_str).unwrap_or(""));

    // Audited: `condition` comes from the constant whitelist in status_condition();
    // everything user-supplied is a bind parameter.
    let filter = format!("owner_id = $1 AND ({condition}) AND (title @ILIKE($2) OR notes @ILIKE($2))");
    let count: i64 = db::query_scalar_dynamic(format!("SELECT count(*) FROM todos WHERE {filter}"))
        .bind(user.id)
        .bind(&pattern)
        .fetch_one(state.reader_for(user.id))
        .timed()
        .await?;
    let rows: Vec<TodoRow> = db::query_as_dynamic(format!(
        "SELECT {} FROM todos WHERE {filter} {TODO_ORDER} LIMIT $3 OFFSET $4",
        todo_columns!()
    ))
    .bind(user.id)
    .bind(&pattern)
    .bind(limit)
    .bind(offset)
    .fetch_all(state.reader_for(user.id))
    .timed()
    .await?;

    Ok(Json(json!({
        "count": count,
        "limit": limit,
        "offset": offset,
        "results": rows.iter().map(TodoRow::to_json).collect::<Vec<_>>(),
    }))
    .into_response())
}

/// POST /todos
pub async fn create(State(state): State<AppState>, VerifiedUser(user): VerifiedUser, body: JsonBody) -> ApiResult {
    body.allow(WRITABLE_FIELDS)?;
    let mut input = TodoInput {
        title: String::new(),
        notes: String::new(),
        priority: 2,
        due_date: None,
        is_done: false,
    };
    input.apply(&body)?;

    let plan = plans::get(&user.plan);
    let mut tx = db::begin(&state.db).await?;
    // Lock the user row so concurrent creates can't exceed the plan limit.
    db::query("SELECT 1 FROM users WHERE id = $1 @FOR_UPDATE")
        .bind(user.id)
        .execute(&mut *tx)
        .timed()
        .await?;
    if let Some(max) = plan.max_todos {
        let count: i64 = db::query_scalar("SELECT count(*) FROM todos WHERE owner_id = $1")
            .bind(user.id)
            .fetch_one(&mut *tx)
            .timed()
            .await?;
        if count >= max {
            let message = format!(
                "Your {} plan allows up to {max} tasks. Upgrade to Pro or delete some tasks.",
                plan.name
            );
            return Err(ApiError::code(StatusCode::FORBIDDEN, "plan_limit_reached", &message));
        }
    }

    let row: TodoRow = db::query_as(concat!(
        "INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) \
         VALUES ($1, $2, $3, $4, @DATE($5), @BOOL($6), CASE WHEN @BOOL($6) THEN @NOW END) RETURNING ",
        todo_columns!()
    ))
    .bind(user.id)
    .bind(&input.title)
    .bind(&input.notes)
    .bind(input.priority)
    .bind(&input.due_date)
    .bind(input.is_done)
    .fetch_one(&mut *tx)
    .timed()
    .await?;
    tx.commit().await?;
    Ok((StatusCode::CREATED, Json(row.to_json())).into_response())
}

async fn fetch(db: &crate::db::Db, owner: i64, id: i64) -> ApiResult<TodoRow> {
    db::query_as(concat!(
        "SELECT ",
        todo_columns!(),
        " FROM todos WHERE id = $1 AND owner_id = $2"
    ))
    .bind(id)
    .bind(owner)
    .fetch_optional(db)
    .timed()
    .await?
    .ok_or_else(ApiError::not_found)
}

/// GET /todos/{id}
pub async fn get(State(state): State<AppState>, VerifiedUser(user): VerifiedUser, Path(id): Path<String>) -> ApiResult {
    let row = fetch(state.reader_for(user.id), user.id, parse_id(&id)?).await?;
    Ok(Json(row.to_json()).into_response())
}

/// PATCH /todos/{id} — only the fields sent are changed.
pub async fn update(
    State(state): State<AppState>,
    VerifiedUser(user): VerifiedUser,
    Path(id): Path<String>,
    body: JsonBody,
) -> ApiResult {
    let id = parse_id(&id)?;
    body.allow(WRITABLE_FIELDS)?;
    let current = fetch(&state.db, user.id, id).await?;
    let mut input = TodoInput::from_row(&current);
    input.apply(&body)?;

    let row: Option<TodoRow> = db::query_as(concat!(
        "UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = @DATE($6), \
           completed_at = CASE WHEN @BOOL($7) = is_done THEN completed_at WHEN @BOOL($7) THEN @NOW END, \
           is_done = @BOOL($7), updated_at = @NOW \
         WHERE id = $1 AND owner_id = $2 RETURNING ",
        todo_columns!()
    ))
    .bind(id)
    .bind(user.id)
    .bind(&input.title)
    .bind(&input.notes)
    .bind(input.priority)
    .bind(&input.due_date)
    .bind(input.is_done)
    .fetch_optional(&state.db)
    .timed()
    .await?;
    let row = row.ok_or_else(ApiError::not_found)?;
    Ok(Json(row.to_json()).into_response())
}

/// DELETE /todos/{id}
pub async fn delete(
    State(state): State<AppState>,
    VerifiedUser(user): VerifiedUser,
    Path(id): Path<String>,
) -> ApiResult {
    let result = db::query("DELETE FROM todos WHERE id = $1 AND owner_id = $2")
        .bind(parse_id(&id)?)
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

/// POST /todos/clear-completed
pub async fn clear_completed(State(state): State<AppState>, VerifiedUser(user): VerifiedUser) -> Response {
    match db::query("DELETE FROM todos WHERE owner_id = $1 AND is_done")
        .bind(user.id)
        .execute(&state.db)
        .timed()
        .await
    {
        Ok(result) => Json(json!({ "deleted": result.rows_affected() })).into_response(),
        Err(e) => ApiError::from(e).into_response(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn like_escaping() {
        assert_eq!(like_pattern("100%_a\\b"), "%100\\%\\_a\\\\b%");
        assert_eq!(like_pattern(""), "%%");
    }

    #[test]
    fn status_filters_are_constants() {
        assert_eq!(status_condition(None), Some("TRUE"));
        assert_eq!(status_condition(Some("done")), Some("is_done"));
        assert_eq!(status_condition(Some("x' OR 1=1 --")), None);
    }
}
