# Taskly backend standard

Everything a Taskly backend must implement, in any language. The
implementations in `backends/` (C, Rust, Go, Django, TypeScript on Bun and Node) follow it and are interchangeable:
they can serve the same database at the same time, and a token issued by one is
accepted by the others.

| Document | Defines |
|---|---|
| [`api/openapi.yaml`](api/openapi.yaml) | Every endpoint, request, response and error |
| [`db/schema.md`](db/schema.md) | Every table and column, value formats, migration rules |
| [`db/migrations/`](db/migrations) | The migrations, for PostgreSQL and SQLite |
| [`conformance/`](conformance) | Black-box tests a backend must pass |
| this file | Sessions, tokens, passwords, validation, CLI, configuration |

The key words MUST, SHOULD and MAY are used as in RFC 2119.

## 1. Sessions

A **session** is one signed-in device: a row in `sessions` (see the schema).

- Signup and login create a session and return an **access token** (JSON) and a
  **refresh token** (cookie).
- `POST /api/v1/auth/refresh` rotates the refresh token: the new token's hash
  replaces `refresh_token_hash`, the old one moves to `previous_refresh_token_hash`,
  `last_used_at`, `ip` and `user_agent` are updated.
- A session ends only when:
  1. the user deletes it (`DELETE /api/v1/sessions…`, account deletion) or an admin does;
  2. it was not refreshed for **365 days** (`last_used_at` + 365 days ≤ now);
  3. its *previous* refresh token is presented again — the token was copied, so the
     session (only that one) is deleted;
  4. the password is reset through the email link — all sessions of the account
     are deleted.

  Changing the password while signed in keeps all sessions unless the request asks
  for `sign_out_other_sessions`.
- Ended sessions are deleted from the table. Expired ones MUST be treated as
  nonexistent and SHOULD be purged (the reference backends purge a user's expired
  sessions at login and when listing).

### Access token (JWT)

HS256, signed with `JWT_SECRET`. Header `{"alg":"HS256","typ":"JWT"}`. Claims:

| Claim | Value |
|---|---|
| `sub` | user id, **as a string** |
| `sid` | session id, **as a string** |
| `iat` | issued at, seconds |
| `exp` | `iat` + `ACCESS_TOKEN_TTL` (900) |
| `typ` | `"access"` |

A request is authenticated when the signature verifies with exactly `alg=HS256`,
`exp` is in the future, `typ` is `access`, **the session `sid` still exists for
user `sub`**, and the user is active. Ending a session therefore invalidates its
access tokens immediately.

### Refresh token

`rt_` + base64url (no padding) of 32 random bytes. Stored only as the lowercase hex
SHA-256 of the whole string. Sent only as this cookie:

```
taskly_refresh=<token>; Path=/api/v1/auth/refresh; Max-Age=31536000; HttpOnly; SameSite=Strict; Secure
```

- `Secure` is controlled by `COOKIE_SECURE` (default on; off only for local HTTP).
- The path limits the cookie to the refresh endpoint: browsers never send it anywhere else.
- `/auth/refresh` MUST reject requests without an `X-Requested-With` header (403,
  code `csrf_check_failed`).
- Responses that end the caller's session(s) send the same cookie with an empty
  value and `Max-Age=0`. An invalid refresh (401) does too.
- The refresh token is never accepted in a body or header and never returned in JSON.

### Personal API tokens

`tk_` + base64url of 32 random bytes; stored as SHA-256 hex plus the first 10
characters (`key_prefix`). Accepted as `Authorization: Bearer tk_…` on `/todos`
endpoints only (not account, sessions or admin). Using one updates `last_used_at`
when it is unset or older than 60 s (it is accurate to a minute: scripts don't write
on every request). They are credentials for scripts, not sessions.

### Email tokens

Verification and reset links carry 32 random bytes, base64url, stored as SHA-256 hex
in `email_tokens`. Verification links live 3 days, reset links 1 hour; both are
single-use. A new email of the same purpose can be requested 60 s after the
previous one. Links point at the frontend: `APP_URL/verify-email?token=…` and
`APP_URL/reset-password?token=…`.

## 2. Passwords

`users.password_hash` holds one of:

| Format | Example | Status |
|---|---|---|
| Argon2id, PHC string | `$argon2id$v=19$m=19456,t=2,p=1$<salt b64>$<hash b64>` | written by all backends |
| PBKDF2-SHA256, Django format | `pbkdf2_sha256$<iterations>$<salt>$<hash b64>` | read-only (imported accounts) |

Backends MUST verify both, MUST write Argon2id (16-byte salt, 32-byte hash,
unpadded standard base64, parameters from `ARGON2_*`), and MUST re-hash on a
successful login when the stored hash is PBKDF2 or uses other Argon2 parameters.
Login MUST spend the same hashing work when the email does not exist.

Password rules (`NewPassword`): 8–1024 characters; not only digits; not one of the
common passwords listed in the conformance suite (case-insensitive); must not
contain the email's local part when that part has ≥ 4 characters, nor equal the email.

## 3. Validation

| Field | Rule |
|---|---|
| email | trimmed and lowercased; 3–254 chars; exactly one `@` with a non-empty local part; domain has a dot, no `..`, no empty labels at the ends; no spaces, control characters or `<>()[]\,;:"` |
| full_name | ≤ 150 characters |
| todo title | 1–200 characters, not blank |
| todo notes | ≤ 10 000 characters (`null` clears) |
| due_date | strict `YYYY-MM-DD`, a real calendar date (`null` clears) |
| API token name | trimmed, 1–100 characters |

Lengths count Unicode code points. Strings with NUL characters are rejected.
Field errors are reported together: `{"error":"Invalid data.","fields":{"title":["…"]}}`.
The English messages in the conformance suite are part of the contract (clients
translate them).

## 4. Plans

| Code | Name | Tasks | API tokens |
|---|---|---|---|
| `free` | Free | 50 | 1 |
| `pro` | Pro | unlimited | 10 |

Limits MUST hold under concurrent requests (lock the user row, or equivalent).
Exceeding one → 403 with code `plan_limit_reached`.

## 5. Rate limiting

`POST /auth/signup`, `/auth/login`, `/auth/refresh`, `/auth/verify-email`,
`/auth/password-reset`, `/auth/password-reset/confirm`: at most `AUTH_RATE_LIMIT`
requests per client IP per fixed minute window → 429 with `Retry-After`. With
`TRUST_PROXY=1` the client IP is the left-most `X-Forwarded-For` address.

## 6. HTTP

- Every response: `X-Content-Type-Options: nosniff`, `Cache-Control: no-store`.
- 401 responses carry `WWW-Authenticate: Bearer`.
- Unknown path → 404, known path with another method → 405 with `Allow`, both JSON errors.
- A trailing slash is ignored (`/api/v1/plans/` = `/api/v1/plans`).
- Request bodies over `MAX_BODY_BYTES` → 413.
- Backends serving HTTP directly SHOULD also enforce the protocol checks in
  `conformance/test_api.py::ProtocolTests` (header size, chunked bodies, keep-alive);
  backends behind an application server MAY leave them to the proxy.

### Read replicas

With `DATABASE_READ_URL` set (PostgreSQL only), a backend MAY serve reads from it:

- only GET/HEAD requests, and only until the request writes (then the primary);
- authentication MUST use the primary: ending a session or deleting an API token
  takes effect at once (§1), which a lagging replica can't guarantee;
- after a user's write, that user's reads use the primary for
  `READ_AFTER_WRITE_SECONDS`, so they see their own changes;
- admin listings may lag by the replication delay.

Commands (`migrate`, `make-admin`) always use `DATABASE_URL`.

## 7. Command line

Every backend ships one executable with these commands:

| Command | Effect |
|---|---|
| `migrate` | apply pending migrations from `spec/db/migrations/<engine>` and exit |
| `serve` | apply pending migrations, then serve HTTP until SIGTERM (graceful) |
| `make-admin <email>` | set `is_admin` for that user; exit 1 if there is no such user |

## 8. Configuration

Environment variables (all backends):

| Variable | Default | Meaning |
|---|---|---|
| `DATABASE_URL` | — | `postgresql://…` or `sqlite:///absolute/path.db` (the primary) |
| `DATABASE_READ_URL` | unset | PostgreSQL replicas for reads (§6, Read replicas) |
| `READ_AFTER_WRITE_SECONDS` | `2` | after a write, the user's reads stay on the primary |
| `HOST`, `PORT` | `0.0.0.0`, `8080` | listen address |
| `DEBUG` | `0` | development mode: relaxed `JWT_SECRET`, `COOKIE_SECURE` defaults to off |
| `JWT_SECRET` | — (required unless `DEBUG`) | ≥ 32 characters; share it between backends that serve one database |
| `ACCESS_TOKEN_TTL` | `900` | seconds |
| `ARGON2_MEMORY_KIB`, `ARGON2_ITERATIONS`, `ARGON2_PARALLELISM` | `19456`, `2`, `1` | password hashing cost |
| `HASH_CONCURRENCY` | number of CPUs | passwords hashed at once; each hash uses `ARGON2_MEMORY_KIB` |
| `COOKIE_SECURE` | `1` (`0` with `DEBUG`) | `Secure` flag on the refresh cookie |
| `APP_URL`, `SITE_NAME` | `http://localhost:3000`, `Taskly` | email links and texts |
| `EMAIL_BACKEND` | `console` | `console` prints emails to stderr; `smtp` sends them |
| `SMTP_URL`, `SMTP_USER`, `SMTP_PASSWORD`, `SMTP_TLS`, `EMAIL_FROM` | | SMTP delivery |
| `AUTH_RATE_LIMIT` | `30` | per IP per minute; `0` disables |
| `TRUST_PROXY` | `0` | take the client IP from `X-Forwarded-For` |
| `CORS_ALLOW_ORIGIN` | unset | allowed origin for cross-origin clients (no credentials) |
| `WORKERS` | `16` | worker threads |
| `DB_POOL_SIZE` | `WORKERS` | database connections (Django: one per thread) |
| `PROCESSES` | `1` | serving processes, for backends with one event loop or interpreter per process (Django, Bun) |
| `MAX_BODY_BYTES` | `1048576` | request body limit |
| `LOG_LEVEL` | `info` | `warn` silences the per-request log line |
| `SERVER_TIMING` | `0` | add a `Server-Timing` header: `db` (with query count), `pool` where measurable, `hash` (password hashing), `app` (the rest), `total` |

In `console` mode emails are printed to stderr as:

```
----- email -----
To: <user@example.com>
Subject: …

…body with the link…
-----------------
```

The conformance suite reads links from this output.

## 9. Conformance

```bash
python3 spec/conformance/run.py c        # or rust, django; see --help
```

`run.py` builds nothing: it starts the backend executable on a scratch database,
runs `test_api.py` against it, and `test_interop.py` starts several backends on
one database to check they are interchangeable.
