//! HTTP/1.1 server: own accept loop on hyper so we control protocol limits,
//! client addresses, security headers, request logging and graceful shutdown.

use std::convert::Infallible;
use std::net::SocketAddr;
use std::time::{Duration, Instant};

use axum::Router;
use axum::body::Body;
use axum::extract::ConnectInfo;
use axum::http::{HeaderValue, Method, Request, Response, StatusCode, header};
use axum::response::IntoResponse;
use http_body_util::BodyExt;
use hyper::body::Incoming;
use hyper::server::conn::http1;
use hyper_util::rt::{TokioIo, TokioTimer};
use hyper_util::server::graceful::GracefulShutdown;
use tokio::net::TcpListener;
use tower::{Layer, ServiceExt};
use tower_http::normalize_path::{NormalizePath, NormalizePathLayer};

use crate::config::Config;
use crate::error::ApiError;
use crate::extract::client_ip;

const MAX_HEADER_BYTES: usize = 16 * 1024;
const MAX_HEADERS: usize = 64;
const SHUTDOWN_GRACE: Duration = Duration::from_secs(15);

type App = NormalizePath<Router>;

/// Enforce the protocol contract shared with the C server before routing.
fn protocol_guard(req: &Request<Incoming>, config: &Config) -> Option<Response<Body>> {
    let reject = |status: StatusCode, message: &str| {
        let mut res = ApiError::new(status, message).into_response();
        res.headers_mut()
            .insert(header::CONNECTION, HeaderValue::from_static("close"));
        Some(res)
    };

    let header_bytes: usize = req.uri().to_string().len()
        + req.method().as_str().len()
        + req
            .headers()
            .iter()
            .map(|(k, v)| k.as_str().len() + v.len() + 4)
            .sum::<usize>();
    if header_bytes > MAX_HEADER_BYTES || req.headers().len() > MAX_HEADERS {
        return reject(
            StatusCode::REQUEST_HEADER_FIELDS_TOO_LARGE,
            "Request headers too large.",
        );
    }
    if req.headers().contains_key(header::TRANSFER_ENCODING) {
        return reject(StatusCode::NOT_IMPLEMENTED, "Chunked request bodies are not supported.");
    }
    if content_length(req).is_some_and(|n| n > config.max_body_bytes as u64) {
        return reject(StatusCode::PAYLOAD_TOO_LARGE, "Request body too large.");
    }
    None
}

fn content_length(req: &Request<Incoming>) -> Option<u64> {
    req.headers()
        .get(header::CONTENT_LENGTH)
        .and_then(|v| v.to_str().ok())
        .and_then(|v| v.parse::<u64>().ok())
}

/// Read and discard a rejected body before answering, so the client sees our
/// response instead of a connection reset (the C server does a lingering close).
/// Bounded in size and time so it can't be used to tie up the server.
async fn drain(req: Request<Incoming>) {
    const DRAIN_LIMIT: u64 = 8 * 1024 * 1024;
    if content_length(&req).is_none_or(|n| n > DRAIN_LIMIT) {
        return;
    }
    let mut body = req.into_body();
    let _ = tokio::time::timeout(Duration::from_secs(5), async {
        while let Some(Ok(_)) = body.frame().await {}
    })
    .await;
}

async fn handle(app: App, config: &Config, addr: SocketAddr, req: Request<Incoming>) -> Response<Body> {
    let started = Instant::now();
    let method = req.method().clone();
    let path = req.uri().path().to_owned();
    let mut req = req;
    req.extensions_mut().insert(ConnectInfo(addr));
    let ip = client_ip(req.headers(), req.extensions(), config.trust_proxy);

    let timing = crate::db::Timing::default();
    let (mut res, timing) = crate::db::TIMING
        .scope(timing, async {
            let res = match protocol_guard(&req, config) {
                Some(res) => {
                    drain(req).await;
                    res
                }
                None => app
                    .oneshot(req.map(Body::new))
                    .await
                    .unwrap_or_else(|e: Infallible| match e {}),
            };
            let t = crate::db::TIMING.with(|t| (t.wait_secs.get(), t.awaits.get(), t.db_secs.get(), t.hash_secs.get()));
            (res, t)
        })
        .await;

    // Bare OPTIONS on a known route (no CORS preflight) → 204, like the C server.
    if method == Method::OPTIONS && res.status() == StatusCode::METHOD_NOT_ALLOWED {
        res = StatusCode::NO_CONTENT.into_response();
    }
    let headers = res.headers_mut();
    headers.insert(header::X_CONTENT_TYPE_OPTIONS, HeaderValue::from_static("nosniff"));
    headers.insert(header::CACHE_CONTROL, HeaderValue::from_static("no-store"));
    if config.server_timing {
        // db: awaiting the database (pool + execution); sql: execution alone (PostgreSQL only).
        let (wait_secs, awaits, sql_secs, hash_secs) = timing;
        let total = started.elapsed().as_secs_f64() * 1000.0;
        let (db_ms, sql_ms, hash_ms) = (wait_secs * 1000.0, sql_secs * 1000.0, hash_secs * 1000.0);
        let sql = if crate::db::engine() == crate::db::Engine::Postgres {
            format!(", sql;dur={sql_ms:.3}")
        } else {
            String::new()
        };
        let value = format!(
            "db;dur={db_ms:.3};desc=\"{awaits} queries\"{sql}, hash;dur={hash_ms:.3}, app;dur={:.3}, total;dur={total:.3}",
            (total - db_ms - hash_ms).max(0.0)
        );
        if let Ok(v) = HeaderValue::from_str(&value) {
            headers.insert("server-timing", v);
        }
    }

    tracing::info!(
        "{ip} {method} {path} {} {:.1}ms",
        res.status().as_u16(),
        started.elapsed().as_secs_f64() * 1000.0
    );
    res
}

pub async fn serve(listener: TcpListener, router: Router, config: Config) -> std::io::Result<()> {
    let app: App = NormalizePathLayer::trim_trailing_slash().layer(router);
    let config: &'static Config = Box::leak(Box::new(config));
    let graceful = GracefulShutdown::new();
    let shutdown = shutdown_signal();
    tokio::pin!(shutdown);

    tracing::info!("listening on {}", listener.local_addr()?);
    loop {
        let (stream, addr) = tokio::select! {
            accepted = listener.accept() => match accepted {
                Ok(conn) => conn,
                Err(e) => {
                    // EMFILE and friends: back off instead of spinning.
                    tracing::error!("accept failed: {e}");
                    tokio::time::sleep(Duration::from_millis(100)).await;
                    continue;
                }
            },
            _ = &mut shutdown => break,
        };
        let _ = stream.set_nodelay(true);

        let app = app.clone();
        let service = hyper::service::service_fn(move |req: Request<Incoming>| {
            let app = app.clone();
            async move { Ok::<_, Infallible>(handle(app, config, addr, req).await) }
        });
        let conn = http1::Builder::new()
            .timer(TokioTimer::new())
            .header_read_timeout(Duration::from_secs(config.idle_timeout_secs))
            .max_headers(MAX_HEADERS * 2) // hard parser cap; the contract limit is checked in protocol_guard
            .keep_alive(true)
            .serve_connection(TokioIo::new(stream), service);
        let conn = graceful.watch(conn);
        tokio::spawn(async move {
            if let Err(e) = conn.await {
                tracing::debug!("connection {addr} ended: {e}");
            }
        });
    }

    tracing::info!("shutting down, finishing in-flight requests");
    drop(listener);
    if tokio::time::timeout(SHUTDOWN_GRACE, graceful.shutdown()).await.is_err() {
        tracing::warn!("some connections did not finish within {SHUTDOWN_GRACE:?}");
    }
    Ok(())
}

async fn shutdown_signal() {
    let ctrl_c = async {
        let _ = tokio::signal::ctrl_c().await;
    };
    #[cfg(unix)]
    let terminate = async {
        match tokio::signal::unix::signal(tokio::signal::unix::SignalKind::terminate()) {
            Ok(mut s) => {
                s.recv().await;
            }
            Err(_) => std::future::pending::<()>().await,
        }
    };
    #[cfg(not(unix))]
    let terminate = std::future::pending::<()>();
    tokio::select! {
        _ = ctrl_c => {},
        _ = terminate => {},
    }
}
