//! Taskly API in Rust: same HTTP contract as the C implementation.
//!
//!     taskly-api serve     apply migrations and start the server (default)
//!     taskly-api migrate   apply migrations and exit

mod config;
mod crypto;
mod error;
mod extract;
mod handlers;
mod jwt;
mod mailer;
mod models;
mod plans;
mod ratelimit;
mod routes;
mod server;
mod session;
mod state;
mod validate;

use std::io::IsTerminal;
use std::process::ExitCode;

use sqlx::postgres::PgPoolOptions;
use tracing_subscriber::EnvFilter;

use crate::config::Config;
use crate::mailer::Mailer;
use crate::state::AppState;

fn main() -> ExitCode {
    let command = std::env::args().nth(1).unwrap_or_else(|| "serve".into());
    if command != "serve" && command != "migrate" {
        eprintln!("usage: taskly-api [serve|migrate]");
        return ExitCode::from(2);
    }

    tracing_subscriber::fmt()
        .with_env_filter(EnvFilter::try_from_env("LOG_LEVEL").unwrap_or_else(|_| EnvFilter::new("info")))
        .with_writer(std::io::stderr)
        .with_ansi(std::io::stderr().is_terminal())
        .with_target(false)
        .init();

    let config = match Config::from_env() {
        Ok(c) => c,
        Err(errors) => {
            for e in errors {
                tracing::error!("config: {e}");
            }
            return ExitCode::FAILURE;
        }
    };

    let runtime = tokio::runtime::Builder::new_multi_thread()
        .worker_threads(config.workers)
        .enable_all()
        .build()
        .expect("failed to build tokio runtime");

    match runtime.block_on(run(&command, config)) {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            tracing::error!("{e}");
            ExitCode::FAILURE
        }
    }
}

async fn run(command: &str, config: Config) -> Result<(), String> {
    let pool = PgPoolOptions::new()
        .max_connections(config.workers as u32)
        .after_connect(|conn, _| {
            Box::pin(async move {
                // All timestamps are exchanged in UTC; CURRENT_DATE is the UTC date.
                sqlx::query("SET TIME ZONE 'UTC'").execute(conn).await.map(|_| ())
            })
        })
        .connect(&config.database_url)
        .await
        .map_err(|e| format!("database connection failed: {e}"))?;

    // sqlx takes a Postgres advisory lock, so concurrent replicas migrate safely.
    sqlx::migrate!("./migrations")
        .run(&pool)
        .await
        .map_err(|e| format!("migrations failed: {e}"))?;
    if command == "migrate" {
        tracing::info!("migrations applied");
        return Ok(());
    }

    if config.debug {
        tracing::warn!("DEBUG mode is on; do not use in production");
    }
    let mailer = Mailer::new(&config)?;
    let listener = tokio::net::TcpListener::bind((config.host.as_str(), config.port))
        .await
        .map_err(|e| format!("cannot listen on {}:{}: {e}", config.host, config.port))?;

    let state = AppState::new(pool.clone(), config.clone(), mailer);
    let router = routes::router(state.clone());
    server::serve(listener, router, config)
        .await
        .map_err(|e| e.to_string())?;

    state.mailer.wait().await;
    pool.close().await;
    Ok(())
}
