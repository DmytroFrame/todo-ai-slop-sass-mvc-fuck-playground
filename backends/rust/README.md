# Taskly API in Rust

The same JSON backend as [`../c-api`](../c-api), reimplemented in Rust. It keeps an
**identical HTTP contract**: endpoints, error format, environment variables, CLI
(`serve` / `migrate`), database schema and console email format. Both implementations
are verified by the same black-box test suite (`c-api/tests/integration_test.py`).

| Concern | Choice |
|---|---|
| HTTP | axum 0.8 on hyper 1 / tokio, own accept loop (protocol limits, graceful shutdown) |
| Database | sqlx 0.9 (PostgreSQL, pool, embedded migrations), own database `taskly_rs` |
| Auth | JWT HS256 access tokens (15 min) + rotating refresh tokens with reuse detection |
| Passwords | **Argon2id** (OWASP baseline); Django/C `pbkdf2_sha256$…` hashes accepted and upgraded on login |
| Email | lettre SMTP (rustls) or console in dev, sent from background tasks |
| TLS | rustls everywhere: no OpenSSL at build or run time |

## Build & run

```bash
cp .env.example .env            # then export it: set -a; . ./.env; set +a
cargo run --release -- migrate
cargo run --release -- serve    # http://localhost:8080
```

Docker, from the repository root: `docker compose up --build api-rs` → <http://localhost:8081>.
A fresh Postgres volume gets the `taskly_rs` database from `docker/initdb/`; on an
existing volume run `CREATE DATABASE taskly_rs;` once.

## Tests

```bash
cargo test                      # unit tests: JWT, passwords, validation, rate limiter
createdb taskly_rs_test
cargo build --release
TEST_DATABASE_URL=postgresql://localhost/taskly_rs_test \
    python3 ../c-api/tests/integration_test.py target/release/taskly-api
```

The integration suite truncates all tables, so it refuses to run unless the database
name ends in `_test`.

## API

Identical to the C API; see the endpoint table in [`../c-api/README.md`](../c-api/README.md#api).
Summary: `/api/v1/auth/{signup,login,refresh,logout,logout-all,verify-email,resend-verification,password-reset,password-reset/confirm}`,
`/api/v1/me` (+ `/password`, `/plan`, `/tokens`), `/api/v1/plans`, `/api/v1/todos` (+ `/{id}`, `/clear-completed`), `/healthz`.

## Browser sessions (cookie mode)

Send `X-Session-Mode: cookie` on auth requests and the refresh token is set as an
httpOnly `SameSite=Strict` cookie (`taskly_refresh`, path `/api/v1/auth`) instead of
being returned in JSON; `/auth/refresh` and `/auth/logout` then read it from the
cookie. Without the header the cookie is ignored, which also blocks CSRF: a
cross-site page can't add a custom header without a CORS preflight.
`COOKIE_SECURE` (default: on unless `DEBUG=1`) adds the `Secure` flag. The full
contract is in [`../openapi/taskly.yaml`](../openapi/taskly.yaml); the web client
in [`../web`](../web) uses this mode.

## Configuration

Same variables as the C API (see `.env.example`). Differences:

- `ARGON2_MEMORY_KIB` (19456), `ARGON2_ITERATIONS` (2), `ARGON2_PARALLELISM` (1) replace
  `PASSWORD_ITERATIONS`, which is ignored here. Hashes with other parameters are
  re-hashed on the next successful login.
- `WORKERS` sets both tokio worker threads and the database pool size.
- `LOG_LEVEL` accepts a tracing filter, e.g. `info` or `taskly_api=debug,sqlx=warn`.

## Notes

- The protocol contract (16 KB header limit, `MAX_BODY_BYTES`, no chunked request bodies)
  is enforced in `server.rs` before routing, so behaviour matches the C server rather
  than hyper's defaults.
- Dynamic SQL exists in one place (the status filter in `handlers/todos.rs`); it is built
  only from a constant whitelist and marked with `AssertSqlSafe`. Everything user-supplied
  is a bind parameter.
- Argon2 runs on tokio's blocking pool so hashing never stalls request handling.
- Rate limiting on `/auth/*` is per process; with several replicas move it to Redis/Postgres.

## Layout

```
src/main.rs              CLI, runtime, migrations
src/server.rs            accept loop, protocol guards, security headers, request log, shutdown
src/routes.rs            routing table, CORS, rate-limit middleware
src/extract.rs           strict JSON body, client IP, JWT / API-token authentication
src/handlers/            auth, account, todos
src/models.rs            User, sessions
src/crypto.rs, jwt.rs    Argon2id + PBKDF2 (legacy), tokens, HS256
src/mailer.rs, plans.rs, ratelimit.rs, validate.rs, config.rs, error.rs
migrations/              SQL schema (same as the C API)
```
