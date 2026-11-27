//! Taskly API in Rust: same HTTP contract as the C implementation.
//!
//!     taskly-api serve               apply migrations and start the server (default)
//!     taskly-api migrate             apply migrations and exit
//!     taskly-api make-admin <email>  grant admin rights to an existing user

mod config;
mod crypto;
mod error;
mod extract;
mod handlers;
mod jwt;
mod mailer;
mod migrate;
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
    let args: Vec<String> = std::env::args().skip(1).collect();
    let command = args.first().cloned().unwrap_or_else(|| "serve".into());
    let valid = matches!(
        (command.as_str(), args.len()),
        ("serve" | "migrate", 0..=1) | ("make-admin", 2)
    );
    if !valid {
        eprintln!("usage: taskly-api [serve | migrate | make-admin <email>]");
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

    match runtime.block_on(run(&command, args.get(1).map(String::as_str), config)) {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            tracing::error!("{e}");
            ExitCode::FAILURE
        }
    }
}

async fn run(command: &str, arg: Option<&str>, config: Config) -> Result<(), String> {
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

    if command == "make-admin" {
        let email = arg.unwrap_or_default().trim().to_lowercase();
        let updated = sqlx::query("UPDATE users SET is_admin = TRUE WHERE email = $1")
            .bind(&email)
            .execute(&pool)
            .await
            .map_err(|e| e.to_string())?;
        pool.close().await;
        return if updated.rows_affected() == 1 {
            println!("{email} is now an admin");
            Ok(())
        } else {
            Err(format!("no user with email {email}"))
        };
    }

    migrate::run(&pool).await?;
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
