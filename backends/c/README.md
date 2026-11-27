# Taskly API in C

A standalone JSON backend for the Taskly SaaS, written in C17 on raw POSIX sockets.
It mirrors the Django app's features as an API (signup, email verification, password
reset, plans, personal API tokens, tasks) and uses its **own PostgreSQL database**.

| Concern | Choice |
|---|---|
| HTTP | own HTTP/1.1 server on POSIX sockets, thread pool, keep-alive, pipelining |
| Database | libpq, connection pool (one connection per worker), embedded SQL migrations |
| JSON | cJSON 1.7.18 (vendored in `third_party/`) |
| Auth | JWT HS256 access tokens (15 min) + rotating opaque refresh tokens with reuse detection |
| Passwords | PBKDF2-SHA256, Django-compatible format (OpenSSL) |
| Email | libcurl SMTP (or console in dev), sent from a background thread |
| Build | CMake, Docker (multi-stage, Debian) |

## Build & run

macOS (Homebrew):

```bash
brew install cmake libpq openssl@3          # curl ships with macOS
cmake -S . -B build && cmake --build build -j
cp .env.example .env                        # then export it, e.g. set -a; . ./.env; set +a
./build/taskly-api migrate
./build/taskly-api serve
```

Debian/Ubuntu: `apt install build-essential cmake libpq-dev libssl-dev libcurl4-openssl-dev`.

Docker, from the repository root: `docker compose up --build api-c` → <http://localhost:8080>.
The compose setup creates the `taskly_c` database on a fresh Postgres volume
(`docker/initdb/`); on an existing volume run `CREATE DATABASE taskly_c;` once.

## Tests

```bash
cmake -S . -B build -DTASKLY_SANITIZE=ON && cmake --build build -j
ctest --test-dir build                       # unit tests: parser, JWT, crypto, validation
createdb taskly_c_test   # the same suite also checks ../rs-api
TEST_DATABASE_URL=postgresql://localhost/taskly_c_test python3 tests/integration_test.py build/taskly-api
```

The integration suite starts the binary itself, reads verification/reset emails from its
console output and covers every endpoint plus protocol edge cases. It refuses to run
unless the database name ends in `_test`, because it truncates all tables.

## API

All bodies are JSON (`Content-Type: application/json`). Errors look like
`{"error": "...", "code": "...", "fields": {"title": ["..."]}}`; unknown body fields are rejected.

**Auth**: `Authorization: Bearer <access_token>`. Personal API tokens (`tk_…`) work for `/todos` only.

| Method | Path | Auth | Notes |
|---|---|---|---|
| GET | `/healthz` | – | checks the DB |
| GET | `/api/v1/plans` | – | Free / Pro with limits |
| POST | `/api/v1/auth/signup` | – | `email`, `password`, `full_name?` → session; sends verification email |
| POST | `/api/v1/auth/login` | – | `email`, `password` → `{access_token, refresh_token, expires_in, user}` |
| POST | `/api/v1/auth/refresh` | – | `refresh_token` → new pair; the old token is revoked |
| POST | `/api/v1/auth/logout` | – | `refresh_token` → 204 |
| POST | `/api/v1/auth/logout-all` | JWT | revokes every session and access token |
| POST | `/api/v1/auth/verify-email` | – | `token` from the email link |
| POST | `/api/v1/auth/resend-verification` | JWT | 60 s cooldown |
| POST | `/api/v1/auth/password-reset` | – | `email` → always 202 |
| POST | `/api/v1/auth/password-reset/confirm` | – | `token`, `new_password` → 204, logs out everywhere |
| GET / PATCH / DELETE | `/api/v1/me` | JWT | profile + plan + usage / `full_name` / `password` |
| POST | `/api/v1/me/password` | JWT | `current_password`, `new_password` → new session |
| PUT | `/api/v1/me/plan` | JWT | `plan`: `free` or `pro` (manual until billing exists) |
| GET / POST | `/api/v1/me/tokens` | JWT | list / create (`name`; raw `key` shown once) |
| DELETE | `/api/v1/me/tokens/{id}` | JWT | revoke |
| GET | `/api/v1/todos` | JWT/API, verified | `status=all\|active\|done\|overdue`, `q`, `limit` ≤ 100, `offset` |
| POST | `/api/v1/todos` | JWT/API, verified | `title`, `notes`, `priority` (`low\|medium\|high`), `due_date`, `is_done` |
| GET / PATCH / DELETE | `/api/v1/todos/{id}` | JWT/API, verified | PATCH changes only the fields sent |
| POST | `/api/v1/todos/clear-completed` | JWT/API, verified | → `{"deleted": n}` |

Email links point to the frontend (`APP_URL/verify-email?token=…`, `APP_URL/reset-password?token=…`),
which calls the endpoints above.

```bash
curl -s localhost:8080/api/v1/auth/signup -H 'Content-Type: application/json' \
     -d '{"email":"me@example.com","password":"Sup3r-secret-pass"}'
# copy the token from the console email, then:
curl -s localhost:8080/api/v1/auth/verify-email -H 'Content-Type: application/json' -d '{"token":"..."}'
curl -s localhost:8080/api/v1/todos -H "Authorization: Bearer $ACCESS" \
     -H 'Content-Type: application/json' -d '{"title":"Ship it","priority":"high"}'
```

## Browser sessions (cookie mode)

Send `X-Session-Mode: cookie` on auth requests and the refresh token is set as an
httpOnly `SameSite=Strict` cookie (`taskly_refresh`, path `/api/v1/auth`) instead of
being returned in JSON; `/auth/refresh` and `/auth/logout` then read it from the
cookie. Without the header the cookie is ignored, which also blocks CSRF: a
cross-site page can't add a custom header without a CORS preflight.
`COOKIE_SECURE` (default: on unless `DEBUG=1`) adds the `Secure` flag. The full
contract is in [`../openapi/taskly.yaml`](../openapi/taskly.yaml); the web client
in [`../web`](../web) uses this mode.

## Security notes

- Only SHA-256 hashes of refresh tokens, API tokens and email tokens are stored.
- Refresh tokens rotate on every use; replaying an old one revokes all sessions of that user.
- `token_version` in the JWT is checked on each request, so password changes, resets and
  logout-all invalidate outstanding access tokens immediately.
- Login runs PBKDF2 even for unknown emails (no timing oracle); reset never reveals whether an email exists.
- Plan limits are enforced under a row lock (`SELECT … FOR UPDATE`), so concurrent requests can't exceed them.
- HTTP: bounded header (16 KB) and body (`MAX_BODY_BYTES`) sizes, strict request-line and
  `Content-Length` parsing, chunked bodies rejected (no smuggling), CR/LF stripped from response headers.
- Rate limiting on `/auth/*` is per process; with several replicas move it to Redis/Postgres.

## Production

Run behind a reverse proxy (nginx, a load balancer) that terminates TLS and buffers slow
clients; set `TRUST_PROXY=1` there so client IPs come from `X-Forwarded-For`. Set `DEBUG=0`,
a random `JWT_SECRET` (≥ 32 chars), SMTP settings and `CORS_ALLOW_ORIGIN` for your frontend.
`SIGTERM` stops accepting connections and finishes in-flight requests.

## Layout

```
src/server.c            sockets, thread pool, keep-alive, error handling
src/http.c              request parser and response serialization
src/app.c               routing table, authentication, JSON helpers
src/handlers_*.c        auth, account and todo endpoints
src/db.c                libpq pool, transactions, migrations
src/crypto.c, jwt.c     OpenSSL wrappers, PBKDF2, base64url, HS256
src/mailer.c            SMTP via libcurl
src/ratelimit.c, plans.c, validate.c, config.c, util.c
tests/unit_tests.c      C unit tests (ctest)
tests/integration_test.py  end-to-end tests over HTTP
```
