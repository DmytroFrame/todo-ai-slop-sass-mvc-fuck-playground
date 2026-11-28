//! Taskly API in Rust: same HTTP contract as the C implementation.
//!
//!     taskly-api serve               apply migrations and start the server (default)
//!     taskly-api migrate             apply migrations and exit
//!     taskly-api make-admin <email>  grant admin rights to an existing user

mod config;
mod crypto;
mod db;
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

use std::str::FromStr;

use sqlx::ConnectOptions;
use sqlx::any::{AnyConnectOptions, AnyPoolOptions};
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

    use tracing_subscriber::layer::SubscriberExt;
    use tracing_subscriber::util::SubscriberInitExt;
    use tracing_subscriber::{Layer, filter};
    let fmt = tracing_subscriber::fmt::layer()
        .with_writer(std::io::stderr)
        .with_ansi(std::io::stderr().is_terminal())
        .with_target(false)
        .with_filter(EnvFilter::try_from_env("LOG_LEVEL").unwrap_or_else(|_| EnvFilter::new("info")));
    let timing =
        db::QueryTimingLayer.with_filter(filter::Targets::new().with_target("sqlx::query", tracing::Level::TRACE));
    tracing_subscriber::registry().with(fmt).with(timing).init();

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

async fn connect(database_url: &str, engine: db::Engine, config: &Config) -> Result<db::Db, String> {
    let url = match engine {
        db::Engine::Sqlite if !database_url.contains('?') => format!("{database_url}?mode=rwc"),
        _ => database_url.to_owned(),
    };
    let mut options = AnyConnectOptions::from_str(&url).map_err(|e| format!("database URL: {e}"))?;
    // Per-statement timings feed Server-Timing (db::QueryTimingLayer); otherwise stay quiet.
    options = if config.server_timing {
        options.log_statements(log::LevelFilter::Debug)
    } else {
        options.disable_statement_logging()
    };
    AnyPoolOptions::new()
        .max_connections(config.db_pool_size)
        .after_connect(move |conn, _| {
            Box::pin(async move {
                let setup = match engine {
                    // All timestamps are exchanged in UTC; CURRENT_DATE is the UTC date. Behind
                    // PgBouncer (transaction mode) the servers must default to UTC as well.
                    db::Engine::Postgres => "SET TIME ZONE 'UTC'",
                    // WAL: readers never block the writer; busy_timeout: writers queue instead of
                    // failing; journal_size_limit: truncate the WAL after a checkpoint.
                    db::Engine::Sqlite => {
                        "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; \
                         PRAGMA foreign_keys = ON; PRAGMA busy_timeout = 10000; \
                         PRAGMA journal_size_limit = 67108864;"
                    }
                };
                sqlx::raw_sql(setup).execute(conn).await.map(|_| ())
            })
        })
        .connect_with(options)
        .await
        .map_err(|e| format!("database connection failed: {e}"))
}

async fn run(command: &str, arg: Option<&str>, config: Config) -> Result<(), String> {
    sqlx::any::install_default_drivers();
    let engine = db::set_engine(&config.database_url)?;
    let pool = connect(&config.database_url, engine, &config).await?;

    if command == "make-admin" {
        let email = arg.unwrap_or_default().trim().to_lowercase();
        let updated = db::query("UPDATE users SET is_admin = TRUE WHERE email = $1")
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

    let read_pool = match &config.database_read_url {
        Some(url) if engine == db::Engine::Postgres => Some(connect(url, engine, &config).await?),
        Some(_) => return Err("DATABASE_READ_URL needs PostgreSQL".into()),
        None => None,
    };
    let state = AppState::new(pool.clone(), read_pool, config.clone(), mailer);
    let router = routes::router(state.clone());
    server::serve(listener, router, config)
        .await
        .map_err(|e| e.to_string())?;

    state.mailer.wait().await;
    pool.close().await;
    Ok(())
}
