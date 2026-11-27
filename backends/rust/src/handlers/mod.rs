use std::collections::HashMap;

use axum::http::StatusCode;

use crate::error::{ApiError, ApiResult};

pub mod account;
pub mod auth;
pub mod sessions;
pub mod todos;

/// A positive integer path id; anything else is a 404.
pub fn parse_id(raw: &str) -> ApiResult<i64> {
    raw.parse::<i64>()
        .ok()
        .filter(|id| *id > 0)
        .ok_or_else(ApiError::not_found)
}

/// Escape LIKE metacharacters and wrap in `%…%`, so the search is a plain substring match.
pub fn like_pattern(q: &str) -> String {
    let mut out = String::with_capacity(q.len() + 2);
    out.push('%');
    for c in q.chars() {
        if matches!(c, '%' | '_' | '\\') {
            out.push('\\');
        }
        out.push(c);
    }
    out.push('%');
    out
}

fn query_int(params: &HashMap<String, String>, name: &str, default: i64, min: i64, max: i64) -> ApiResult<i64> {
    match params.get(name) {
        None => Ok(default),
        Some(raw) => raw
            .parse::<i64>()
            .map(|v| v.clamp(min, max))
            .map_err(|_| ApiError::new(StatusCode::BAD_REQUEST, "limit and offset must be integers.")),
    }
}

/// `limit` (default 50, clamped to 1..100) and `offset`.
pub fn paging(params: &HashMap<String, String>) -> ApiResult<(i64, i64)> {
    Ok((
        query_int(params, "limit", 50, 1, 100)?,
        query_int(params, "offset", 0, 0, 1_000_000_000)?,
    ))
}
