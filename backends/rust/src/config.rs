//! Configuration from environment variables (same names as the C API).

use std::env;

#[derive(Debug, Clone)]
pub struct Config {
    pub debug: bool,
    pub host: String,
    pub port: u16,
    pub workers: usize,
    /// DB_POOL_SIZE, defaults to WORKERS.
    pub db_pool_size: u32,
    pub max_body_bytes: usize,
    pub idle_timeout_secs: u64,
    pub trust_proxy: bool,
    pub cors_allow_origin: Option<String>,

    pub database_url: String,
    /// DATABASE_READ_URL: replicas for reads (PostgreSQL), optional.
    pub database_read_url: Option<String>,
    /// READ_AFTER_WRITE_SECONDS: after a write, the user's reads stay on the primary.
    pub read_after_write_secs: i64,

    pub jwt_secret: String,
    pub access_token_ttl: i64,
    pub argon2_memory_kib: u32,
    pub argon2_iterations: u32,
    pub argon2_parallelism: u32,
    /// HASH_CONCURRENCY: hashes computed at once (each uses argon2_memory_kib).
    pub hash_concurrency: usize,

    pub app_url: String,
    pub site_name: String,

    pub email_backend: EmailBackend,
    pub smtp_url: Option<String>,
    pub smtp_user: Option<String>,
    pub smtp_password: Option<String>,
    pub smtp_tls: bool,
    pub email_from: String,

    pub auth_rate_limit: u32,
    /// Secure flag on the refresh-token cookie (browsers only send it over HTTPS).
    pub cookie_secure: bool,
    /// Add a Server-Timing header (db, hash, app).
    pub server_timing: bool,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum EmailBackend {
    Console,
    Smtp,
}

fn var(name: &str) -> Option<String> {
    env::var(name).ok().filter(|v| !v.is_empty())
}

fn var_or(name: &str, default: &str) -> String {
    var(name).unwrap_or_else(|| default.to_owned())
}

fn var_bool(name: &str, default: bool) -> bool {
    match var(name) {
        Some(v) => matches!(v.to_ascii_lowercase().as_str(), "1" | "true" | "yes" | "on"),
        None => default,
    }
}

fn var_num<T>(name: &str, default: T, min: T, max: T, errors: &mut Vec<String>) -> T
where
    T: std::str::FromStr + PartialOrd + Copy + std::fmt::Display,
{
    match var(name) {
        None => default,
        Some(raw) => match raw.parse::<T>() {
            Ok(v) if v >= min && v <= max => v,
            _ => {
                errors.push(format!("{name} must be an integer in [{min}, {max}]"));
                default
            }
        },
    }
}

impl Config {
    pub fn from_env() -> Result<Config, Vec<String>> {
        let mut errors = Vec::new();
        let debug = var_bool("DEBUG", false);

        let jwt_secret = match var("JWT_SECRET") {
            Some(s) if s.len() < 32 => {
                errors.push("JWT_SECRET must be at least 32 characters".into());
                s
            }
            Some(s) => s,
            None if debug => "dev-insecure-jwt-secret-change-me-please-0123456789".into(),
            None => {
                errors.push("JWT_SECRET must be set when DEBUG is off".into());
                String::new()
            }
        };

        let email_backend = match var_or("EMAIL_BACKEND", "console").as_str() {
            "console" => EmailBackend::Console,
            "smtp" => EmailBackend::Smtp,
            _ => {
                errors.push("EMAIL_BACKEND must be 'console' or 'smtp'".into());
                EmailBackend::Console
            }
        };
        let smtp_url = var("SMTP_URL");
        if email_backend == EmailBackend::Smtp && smtp_url.is_none() {
            errors.push("SMTP_URL is required when EMAIL_BACKEND=smtp".into());
        }

        let workers = var_num("WORKERS", 16, 1, 4096, &mut errors);
        let db_pool_size = var_num("DB_POOL_SIZE", workers as u32, 1, 1024, &mut errors);
        let config = Config {
            debug,
            host: var_or("HOST", "0.0.0.0"),
            port: var_num("PORT", 8080, 1, 65535, &mut errors),
            workers,
            db_pool_size,
            max_body_bytes: var_num("MAX_BODY_BYTES", 1024 * 1024, 1024, 64 * 1024 * 1024, &mut errors),
            idle_timeout_secs: var_num("IDLE_TIMEOUT", 10, 1, 3600, &mut errors),
            trust_proxy: var_bool("TRUST_PROXY", false),
            cors_allow_origin: var("CORS_ALLOW_ORIGIN"),
            database_url: var_or("DATABASE_URL", "postgresql://taskly:taskly@localhost:5432/taskly_rs"),
            database_read_url: var("DATABASE_READ_URL").filter(|v| !v.is_empty()),
            read_after_write_secs: var_num("READ_AFTER_WRITE_SECONDS", 2, 0, 3600, &mut errors),
            jwt_secret,
            access_token_ttl: var_num("ACCESS_TOKEN_TTL", 15 * 60, 30, 24 * 3600, &mut errors),
            argon2_memory_kib: var_num("ARGON2_MEMORY_KIB", 19 * 1024, 8, 4 * 1024 * 1024, &mut errors),
            argon2_iterations: var_num("ARGON2_ITERATIONS", 2, 1, 100, &mut errors),
            argon2_parallelism: var_num("ARGON2_PARALLELISM", 1, 1, 64, &mut errors),
            hash_concurrency: var_num(
                "HASH_CONCURRENCY",
                std::thread::available_parallelism().map_or(1, |n| n.get()),
                1,
                1024,
                &mut errors,
            ),
            app_url: var_or("APP_URL", "http://localhost:3000")
                .trim_end_matches('/')
                .to_owned(),
            site_name: var_or("SITE_NAME", "Taskly"),
            email_backend,
            smtp_url,
            smtp_user: var("SMTP_USER"),
            smtp_password: var("SMTP_PASSWORD"),
            smtp_tls: var_bool("SMTP_TLS", true),
            email_from: var_or("EMAIL_FROM", "noreply@localhost"),
            auth_rate_limit: var_num("AUTH_RATE_LIMIT", 30, 0, 100_000, &mut errors),
            cookie_secure: var_bool("COOKIE_SECURE", !debug),
            server_timing: var_bool("SERVER_TIMING", false),
        };

        if errors.is_empty() { Ok(config) } else { Err(errors) }
    }
}
