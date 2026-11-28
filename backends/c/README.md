# Taskly backend in C

A conformant implementation of the [Taskly standard](../../spec/README.md), written in
C17 on raw POSIX sockets: its own HTTP/1.1 server, libpq, OpenSSL, libcurl and cJSON.

| Concern | Choice |
|---|---|
| HTTP | own HTTP/1.1 server: event loop (epoll / kqueue) + handler thread pool, keep-alive, pipelining, strict parsing |
| Database | PostgreSQL (libpq) or SQLite, one connection per worker; SQL written once with portable markers (`src/sql_dialect.c`) |
| Migrations | `spec/db/migrations/<engine>`, embedded into the binary at build time |
| Passwords | Argon2id via OpenSSL `EVP_KDF` (needs OpenSSL ≥ 3.2); legacy PBKDF2 verify |
| Tokens | HS256 JWT, SHA-256 hashes, OpenSSL RNG |
| JSON | cJSON 1.7.18 (vendored in `third_party/`) |
| Email | SMTP via libcurl, or console |

## Build

```bash
# macOS
brew install cmake libpq openssl@3
# Debian/Ubuntu (trixie / 24.04+ for OpenSSL ≥ 3.2)
apt install build-essential cmake libpq-dev libssl-dev libcurl4-openssl-dev

cmake -S . -B build && cmake --build build -j
ctest --test-dir build                        # unit tests: parser, JWT, Argon2/PBKDF2, validation, poller, server
cmake -S . -B build -DTASKLY_SANITIZE=ON      # ASan + UBSan build
```

The migrations are read from `../../spec` at configure time (`-DTASKLY_SPEC_DIR=…`
to point elsewhere). Adding a migration file needs only a rebuild.

## Run

```bash
cp ../../deploy/backend.env.example ../../deploy/backend.env   # edit, then:
set -a; . ../../deploy/backend.env; set +a
./build/taskly-api migrate
./build/taskly-api make-admin you@example.com
./build/taskly-api serve
```

Docker, from the repository root: `docker compose up --build api-c`.

## Concurrency

One event-loop thread (epoll on Linux, kqueue on macOS/BSD; `src/poller.c`) owns
the listening socket and every connection: it accepts, reads into per-connection
buffers and parses request heads. Idle keep-alive connections cost a descriptor and
a few hundred bytes, no thread. When a whole request (head + `Content-Length` body)
is buffered, the connection is queued for one of `WORKERS` handler threads, which
run the blocking handler (libpq/SQLite, Argon2, SMTP), write the response and hand
the connection back to the loop for its next, possibly already pipelined, request.

| Variable | Default | Meaning |
|---|---|---|
| `WORKERS` | `16` | handler threads: requests handled at once, not connections |
| `DB_POOL_SIZE` | `WORKERS` | database connections |
| `MAX_CONNECTIONS` | `65536` | open connections; one more gets `503` and is closed. Capped by `ulimit -n` (the server raises its soft limit towards the hard one) |
| `IDLE_TIMEOUT` | `10` | seconds a connection may sit idle or half-sent before it is closed |

Requests per connection are capped at 1000. On SIGTERM the server stops accepting,
closes idle connections, finishes queued and in-flight requests (answered with
`Connection: close`) and exits 0. With `SERVER_TIMING=1` the header also carries
`queue`: how long the complete request waited for a free worker (not part of `total`).

Workers write responses themselves (a blocking-style `sendmsg`, waiting up to
`IDLE_TIMEOUT` when the socket buffer is full): responses are small and normally go
out in one call, and a slow reader is what the reverse proxy in front absorbs.

## Conformance

```bash
python3 ../../spec/conformance/run.py c        # from anywhere; see spec/README.md §9
```

## Layout

```
src/server.c, http.c     event loop, worker pool, HTTP/1.1 parsing and limits
src/poller.c             epoll / kqueue behind one small interface
src/app.c                routes, authentication, sessions, cookies, shared helpers
src/handlers_auth.c      signup, login, refresh, email verification, password reset
src/handlers_sessions.c  /sessions and /admin
src/handlers_account.c   /me, password change, plan, API tokens
src/handlers_todos.c     /todos
src/db.c                 connection pool, transactions, migration runner
src/crypto.c, jwt.c      Argon2id, PBKDF2, SHA-256, base64, HS256
src/mailer.c, ratelimit.c, plans.c, validate.c, config.c, util.c
cmake/embed_migrations.cmake   embeds spec/db/migrations/postgres
tests/unit_tests.c       unit tests (ctest), including the server over loopback
```

Run it behind a reverse proxy that terminates TLS (`TRUST_PROXY=1` there).
