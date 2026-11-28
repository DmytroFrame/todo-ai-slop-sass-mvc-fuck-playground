# Taskly backend: Go

An implementation of the [Taskly backend standard](../../spec/README.md) in Go. It is
interchangeable with the other backends: same database, same tokens, same API.

## Stack

| Concern | Choice |
|---|---|
| HTTP | [Fiber v3](https://gofiber.io) (v3.7.0) routing on [fasthttp](https://github.com/valyala/fasthttp) (v1.78.0) |
| PostgreSQL | [pgx v5](https://github.com/jackc/pgx) (v5.13.0), `pgxpool` |
| SQLite | [modernc.org/sqlite](https://gitlab.com/cznic/sqlite) (v1.62.0): pure Go, no cgo |
| Passwords | `golang.org/x/crypto/argon2` (v0.59.0); PBKDF2 from the standard library |
| JWT, SMTP, logs | standard library only (`crypto/hmac`, `net/smtp`, `log/slog`) |

The binary is static (`CGO_ENABLED=0`), and the Docker image is about 18 MB.

## Layout

```
cmd/taskly-api/     CLI: migrate | serve | make-admin <email>
internal/
  config/           environment (spec §8), every problem reported at once
  db/               Executor/Database interfaces, pgx + SQLite engines, the SQL
                    marker dialect (dialect.go), migration runner, read replicas
  reqctx/           per-request state (a context.Context): replica eligibility, timings
  security/         Argon2id/PBKDF2 hasher with HASH_CONCURRENCY slots, JWT, tokens
  validate/ plans/  input rules (spec §3), plans and limits (spec §4)
  ratelimit/        fixed-window per-IP limiter (spec §5)
  mail/             console (stderr) and background SMTP mailers
  api/              JSON errors, strict JSON bodies, request wrapper, paging/ids
  users/ session/   user rows; sessions, refresh cookie, access tokens
  guard/            authentication (always on the primary)
  app/              composition root (the services) and the Route type
  auth/ account/ sessions/ admin/ todos/
                    the modules: routes + services
  server/           fasthttp server + Fiber app + the cross-cutting HTTP rules
```

Modules return `[]app.Route`; `server` registers them on Fiber and derives the
404/405/`Allow` table from the same list. SQL is written once with the portable
markers (`@NOW`, `@TS(x)`, `@FOR_UPDATE`, …, the same set as the C, Rust and
TypeScript backends) and expanded per engine once per statement.

## Run

```bash
cd backends/go
go build -o build/taskly-api ./cmd/taskly-api
DEBUG=1 DATABASE_URL=sqlite:///tmp/taskly.sqlite3 bin/taskly-api serve
```

`bin/taskly-api` runs `build/taskly-api`. Migrations are read at runtime from
`spec/db/migrations/<engine>` (`go:embed` can't reach outside the module): from
`TASKLY_SPEC_DIR`, or the `spec/` directory found walking up from the binary or the
working directory. The Docker image sets `TASKLY_SPEC_DIR=/app/spec`.

```bash
go vet ./... && go test ./...
python3 spec/conformance/run.py go --protocol --db sqlite      # from the repo root, once run.py knows "go"
docker build -f backends/go/Dockerfile .                       # build context: the repository root
```

## Notes

- **HTTP server.** A plain `fasthttp.Server` runs `app.Handler()` instead of
  `app.Listen`: Fiber's own server error handler replays the middleware chain for
  requests that failed to parse, and the protocol answers are simpler to own here.
  The handler wrapper does, before Fiber routes: header count, chunked bodies (501),
  body limit (413), trailing slash, 404/405 with `Allow`, bare `OPTIONS`; after:
  `nosniff`, `no-store`, CORS, `Server-Timing`, the request log.
- **Raw protocol checks** (`--protocol`) pass. Three needed care with fasthttp:
  - *Chunked bodies*: with `StreamRequestBody` fasthttp hands a chunked request to
    the handler before reading it, so it gets 501 at once.
  - *Huge Content-Length*: even when streaming, fasthttp pre-reads up to 8 KiB of the
    body before the handler runs, which blocks when the client sends nothing. The
    `HeaderReceived` hook zeroes the length of a body beyond `MAX_BODY_BYTES` + 8 MiB
    and marks the request, which is answered 413 and closed. Smaller oversized bodies
    are read and discarded first, so the client sees the 413 rather than a reset.
  - *431*: fasthttp's read buffer (16 KiB) bounds the header block. When it
    overflows, the rest of the headers is drained (≤ 200 ms) before answering:
    closing a socket with unread data resets it and the client would lose the 431.
- **Server-Timing** (`SERVER_TIMING=1`): `db;dur=…;desc="N queries", pool;dur=…,
  hash;dur=…, app;dur=…, total;dur=…`. On PostgreSQL every call acquires its
  connection explicitly, so `pool` is the wait for a pgxpool connection and `db`
  the queries alone. On SQLite `pool` is the wait for the writer connection in
  transactions; other waits are inside `db` (database/sql acquires internally).
- **SQLite** uses two `database/sql` pools on one WAL file: read-only statements
  (`SELECT …`) use `DB_POOL_SIZE` reader connections, writes and transactions a
  single writer connection (`_txlock=immediate`: `BEGIN IMMEDIATE`). Writers queue
  in Go instead of sleeping in SQLite's busy handler; other processes are handled by
  `busy_timeout=10000`. Readers see every commit at once, so "authentication on the
  primary" holds for both pools. PRAGMAs: WAL, `synchronous=NORMAL`,
  `foreign_keys=ON`, `busy_timeout=10000`, `journal_size_limit=67108864`.
- **No connection is held while hashing**: login reads the user, releases the
  connection, then verifies; the password reset checks the link and hashes the new
  password *before* its transaction, which then consumes the link (a concurrent use
  of the same link fails; an invalid password leaves the link usable).
- **Authentication** is one query on the primary (session ⋈ user, or API token ⋈
  user); an API token's `last_used_at` is written at most once a minute.
- **Refresh** is one atomic `UPDATE … RETURNING`; otherwise a `DELETE` of the session
  holding the token as current or previous, logging replays.
- **Read replicas**: GET/HEAD data reads use `DATABASE_READ_URL` unless the user wrote
  within `READ_AFTER_WRITE_SECONDS` (a fixed table of 65 536 per-user slots).
- **Concurrency**: `WORKERS` has no thread pool to size (goroutines; `GOMAXPROCS`
  sets the threads): it is only the default of `DB_POOL_SIZE`. `PROCESSES` is not
  used — one Go process uses every CPU. `HASH_CONCURRENCY` defaults to `GOMAXPROCS`.
- **Shutdown**: SIGTERM/SIGINT stop accepting, finish in-flight requests (up to
  15 s), wait for queued SMTP emails, exit 0.
- `LOG_LEVEL=warn` silences the per-request line; logs are `log/slog` text on stderr.
