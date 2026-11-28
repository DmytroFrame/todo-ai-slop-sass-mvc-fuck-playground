# Taskly

A task-management SaaS built around **one written standard** and several
interchangeable implementations of it: backends in C, Rust, Go, Django and TypeScript
(Bun + Elysia, Bun + Express, Node + Express), and a SolidJS
web client. Any backend can serve the same database, and the web client works with
any of them.

```
spec/                       THE STANDARD — read this first
  README.md                 sessions, tokens, passwords, validation, CLI, configuration
  api/openapi.yaml          every endpoint, request, response and error
  db/schema.md              every entity and column, type mapping, migration protocol
  db/migrations/postgres/   migrations (PostgreSQL)
  db/migrations/sqlite/     the same migrations (SQLite)
  db/check_parity.py        proves both migration sets describe one schema
  conformance/              black-box tests every backend must pass + interop tests

backends/
  c/                        C17, own HTTP server, libpq/SQLite, OpenSSL
  rust/                     axum, sqlx (PostgreSQL/SQLite), rustls
  go/                       Fiber v3 (fasthttp), pgx, modernc SQLite (pure Go)
  django/                   plain Django JSON API (PostgreSQL/SQLite)
  typescript/               one codebase: Bun + Elysia, Bun + Express, Node + Express; raw SQL

frontend/                   SolidJS + TypeScript, types generated from the OpenAPI file
deploy/backend.env.example  configuration shared by every backend
docker-compose.yml          PostgreSQL (primary + 3 replicas) behind PgBouncer, all four backends, the web app
deploy/postgres/            replication setup and PgBouncer configuration
Makefile                    build and test everything
```

## Highlights

- **Sessions you can see and end.** Every login is a session (a device). Users list
  and end their sessions; admins see and end anyone's. A session ends only when it
  is deleted, after a year without use, or for security (a replayed refresh token
  ends that session; a password reset by email ends all of them).
- **JWT access tokens + rotating refresh tokens.** The access token (15 min) carries
  the session id and dies with the session. The refresh token lives only in an
  httpOnly `SameSite=Strict` cookie that the browser sends to the refresh endpoint
  and nowhere else.
- **Argon2id passwords**, with legacy PBKDF2 hashes accepted and upgraded. All three
  backends check the same OpenSSL reference vector.
- **One schema, two engines.** The same numbered migrations for PostgreSQL and SQLite,
  applied by every backend with the same protocol (checksums, lock), so backends
  share a `schema_migrations` table and a database.

## Quick start

```bash
docker compose up --build          # http://localhost:3000 (UI), :8081 C, :8082 Rust, :8083 Django, :8084 Bun, :8085 Bun+Express, :8086 Node+Express, :8087 Go
docker compose exec api-rust taskly-api make-admin you@example.com
```

Verification and reset emails are printed in the backend logs
(`docker compose logs api-rust`).

## Development

Requirements: CMake and OpenSSL ≥ 3.2 + libpq + libcurl (C), Rust 1.85+ (Rust),
Python 3.12+ (Django and the test tools), Go 1.26+, Bun 1.4+, Node 24+, PostgreSQL with `psql`.

```bash
make build                                    # everything
make test PG_URL=postgresql://localhost:5432  # unit, schema parity, conformance, SQLite, browser e2e
```

Individual parts have their own READMEs: [`spec`](spec/README.md),
[`backends/c`](backends/c/README.md), [`backends/rust`](backends/rust/README.md),
[`backends/go`](backends/go/README.md), [`backends/django`](backends/django/README.md),
[`backends/typescript`](backends/typescript/README.md),
[`frontend`](frontend/README.md), [`loadtest`](loadtest/README.md).

## Adding a backend in another language

1. Implement `spec/api/openapi.yaml` and the rules in `spec/README.md`.
2. Apply `spec/db/migrations/<engine>` with the protocol in `spec/db/schema.md`.
3. Ship one executable with `migrate`, `serve` and `make-admin <email>`, configured
   by the variables in `deploy/backend.env.example`.
4. `python3 spec/conformance/run.py ./path/to/your-executable` — then add it to
   `run.py`'s known backends and run the interop suite with the others.

## Changing the standard

Edit the spec first (API, schema, conformance tests), then every backend, then the
frontend (`npm run gen:api` shows what broke). Never edit an applied migration: add
the next numbered file to both `postgres/` and `sqlite/` and keep
`make spec-check` green.
