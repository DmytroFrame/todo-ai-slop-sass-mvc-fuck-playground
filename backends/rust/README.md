# Taskly backend in Rust

A conformant implementation of the [Taskly standard](../../spec/README.md): axum on
hyper/tokio, sqlx, Argon2id, rustls. Interchangeable with the C and Django backends
on the same database.

| Concern | Choice |
|---|---|
| HTTP | axum 0.8 on hyper 1, own accept loop (protocol limits, graceful shutdown) |
| Database | PostgreSQL or SQLite via the sqlx 0.9 `Any` driver; pool size = `WORKERS`; portable SQL markers (`src/db.rs`) |
| Migrations | `spec/db/migrations/<engine>`, embedded by `build.rs`, own runner (`src/migrate.rs`) |
| Passwords | Argon2id (`argon2` crate) on the blocking pool; legacy PBKDF2 verify |
| Tokens | HS256 (`jsonwebtoken`), SHA-256 hashes |
| Email | lettre (SMTP over rustls), or console |

## Build, test, run

```bash
cargo test                 # unit tests: JWT, Argon2 (OpenSSL reference vector), PBKDF2, validation
cargo build --release

set -a; . ../../deploy/backend.env; set +a     # see deploy/backend.env.example
./target/release/taskly-api migrate
./target/release/taskly-api make-admin you@example.com
./target/release/taskly-api serve
```

`build.rs` reads the migrations from `../../spec` (override with `TASKLY_SPEC_DIR`).
Docker, from the repository root: `docker compose up --build api-rs`.

## Conformance

```bash
python3 ../../spec/conformance/run.py rust
```

## Layout

```
src/main.rs           CLI (serve, migrate, make-admin), runtime
src/server.rs         accept loop, protocol limits, security headers, request log, shutdown
src/routes.rs         routing table, CORS, rate-limit middleware
src/extract.rs        strict JSON bodies, client IP, authentication (SessionUser, AdminUser, VerifiedUser)
src/session.rs        session rows, refresh cookie, access tokens
src/handlers/         auth, sessions + admin, account, todos
src/migrate.rs        migration runner (spec/db/schema.md protocol)
src/crypto.rs, jwt.rs Argon2id, PBKDF2, tokens, HS256
src/models.rs, mailer.rs, plans.rs, ratelimit.rs, validate.rs, config.rs, error.rs
```
