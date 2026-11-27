//! Routing table (same paths as the C API).

use axum::Router;
use axum::extract::{DefaultBodyLimit, Request, State};
use axum::http::{HeaderValue, Method, StatusCode, header};
use axum::middleware::{self, Next};
use axum::response::{IntoResponse, Response};
use axum::routing::{delete, get, post, put};
use tower_http::cors::{AllowOrigin, CorsLayer};

use crate::error::ApiError;
use crate::extract::client_ip;
use crate::handlers::{account, auth, sessions, todos};
use crate::models::now_unix;
use crate::state::AppState;

pub fn router(state: AppState) -> Router {
    // Per-IP rate limit on unauthenticated auth endpoints.
    let limited = Router::new()
        .route("/api/v1/auth/signup", post(auth::signup))
        .route("/api/v1/auth/login", post(auth::login))
        .route("/api/v1/auth/refresh", post(auth::refresh))
        .route("/api/v1/auth/verify-email", post(auth::verify_email))
        .route("/api/v1/auth/password-reset", post(auth::password_reset))
        .route(
            "/api/v1/auth/password-reset/confirm",
            post(auth::password_reset_confirm),
        )
        .route_layer(middleware::from_fn_with_state(state.clone(), rate_limit));

    let mut router = Router::new()
        .route("/healthz", get(account::healthz))
        .route("/api/v1/plans", get(account::plans))
        .route("/api/v1/sessions", get(sessions::list).delete(sessions::delete_all))
        .route("/api/v1/sessions/current", delete(sessions::delete_current))
        .route("/api/v1/sessions/{id}", delete(sessions::delete_one))
        .route("/api/v1/admin/users", get(sessions::admin_users))
        .route(
            "/api/v1/admin/users/{id}/sessions",
            delete(sessions::admin_delete_user_sessions),
        )
        .route("/api/v1/admin/sessions", get(sessions::admin_sessions))
        .route("/api/v1/admin/sessions/{id}", delete(sessions::admin_delete_session))
        .route("/api/v1/auth/resend-verification", post(auth::resend_verification))
        .route(
            "/api/v1/me",
            get(account::me).patch(account::me_update).delete(account::me_delete),
        )
        .route("/api/v1/me/password", post(account::me_password))
        .route("/api/v1/me/plan", put(account::me_plan))
        .route(
            "/api/v1/me/tokens",
            get(account::tokens_list).post(account::tokens_create),
        )
        .route("/api/v1/me/tokens/{id}", delete(account::tokens_delete))
        .route("/api/v1/todos", get(todos::list).post(todos::create))
        .route("/api/v1/todos/clear-completed", post(todos::clear_completed))
        .route(
            "/api/v1/todos/{id}",
            get(todos::get).patch(todos::update).delete(todos::delete),
        )
        .merge(limited)
        .fallback(|| async { ApiError::not_found() })
        .method_not_allowed_fallback(|| async { ApiError::new(StatusCode::METHOD_NOT_ALLOWED, "Method not allowed.") })
        .layer(DefaultBodyLimit::max(state.config.max_body_bytes));

    if let Some(origin) = &state.config.cors_allow_origin {
        let allow_origin = if origin == "*" {
            AllowOrigin::any()
        } else {
            AllowOrigin::exact(HeaderValue::from_str(origin).expect("CORS_ALLOW_ORIGIN must be a valid header value"))
        };
        router = router.layer(
            CorsLayer::new()
                .allow_origin(allow_origin)
                .allow_headers([header::AUTHORIZATION, header::CONTENT_TYPE])
                .allow_methods([
                    Method::GET,
                    Method::POST,
                    Method::PUT,
                    Method::PATCH,
                    Method::DELETE,
                    Method::OPTIONS,
                ])
                .max_age(std::time::Duration::from_secs(600)),
        );
    }

    router.with_state(state)
}

async fn rate_limit(State(state): State<AppState>, req: Request, next: Next) -> Response {
    let ip = client_ip(req.headers(), req.extensions(), state.config.trust_proxy);
    match state
        .limiter
        .check(&format!("auth|{ip}"), state.config.auth_rate_limit, now_unix())
    {
        Ok(()) => next.run(req).await,
        Err(retry_after) => ApiError::new(StatusCode::TOO_MANY_REQUESTS, "Too many requests, slow down.")
            .with_header(header::RETRY_AFTER, &retry_after.to_string())
            .into_response(),
    }
}
