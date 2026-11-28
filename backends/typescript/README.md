# Taskly backend on Bun + Elysia

A conformant implementation of the [Taskly standard](../../spec/README.md) in
TypeScript on [Bun](https://bun.sh) with the [Elysia](https://elysiajs.com) router.
It serves the same database as the C, Rust and Django backends, interchangeably.

| Concern | Choice |
|---|---|
| HTTP | `Bun.serve` + Elysia routes; spec rules (errors, 404/405, CORS, headers, limits) in `src/app.ts` |
| Database | raw SQL, written once with the portable markers of the other backends (`src/core/db/dialect.ts`); PostgreSQL via `Bun.SQL` (pooled), SQLite via `bun:sqlite` |
| Replicas | `DATABASE_READ_URL`: GET/HEAD read from replicas, a writer's reads stay on the primary (`src/core/db/index.ts`) |
| Migrations | `spec/db/migrations/<engine>`, read at runtime (`TASKLY_SPEC_DIR`), same protocol as the others |
| Passwords | Argon2id via `node:crypto` (16-byte salt, OpenSSL reference vector), PBKDF2 legacy, `HASH_CONCURRENCY` slots |
| Tokens | HS256 JWT and SHA-256 with `node:crypto`, no JWT library |
| Email | console or SMTP (nodemailer), sent in the background |
| Logs | pino, JSON to stderr |
| Tests | `bun test` (unit), `spec/conformance` (black box) |

## Layout

```
src/main.ts              CLI: migrate | serve | make-admin; Bun.serve; graceful shutdown
src/config.ts            environment → Config, every problem reported at once
src/container.ts         composition root: builds the services and injects them into modules
src/app.ts               cross-cutting HTTP rules around the Elysia routes
src/core/                no business logic: db (engines, dialect, migrations, replica
                         routing), http (body, params, context, rate limit, responses),
                         security (passwords, JWT, tokens), mail, log, plans, validation
src/modules/<domain>/    one folder per area of the API:
  routes.ts              HTTP: parse and authorize the request, call the service, respond
  service.ts             the use cases, in SQL, with the database chosen per read/write
  model.ts               rows ↔ JSON and input validation (where the domain has one)
  auth/guard.ts          authentication for the other modules
tests/                   unit tests
```

Adding a feature means a module folder (or a function in one) and a `.use()` in
`src/app.ts`. Modules get their dependencies from the `Container` and talk to each
other only through exported functions and types (`users/repository.ts`,
`sessions/service.ts`, `auth/guard.ts`), so a service can be swapped in one place —
e.g. a Redis-backed `RateLimiter` for several instances.

## Run

```bash
brew install bun   # or curl -fsSL https://bun.sh/install | bash
bun install
set -a; . ../../deploy/backend.env; set +a
bin/taskly-api migrate
bin/taskly-api serve
bun test           # unit tests
bunx tsc --noEmit  # type check
```

Docker, from the repository root: `docker compose up --build api-bun`.

## Notes

- **SQLite**: one connection for the process (JavaScript runs on one thread). A
  transaction spans `await`s, so while one is open the other statements wait for it
  (`src/core/db/sqlite.ts`); writes are serialized anyway by SQLite.
- **Run it behind a reverse proxy.** `Bun.serve` (1.4.3 and 1.4.4) sends no response
  to HTTP/1.1 *pipelined* requests when the first one is handled asynchronously:

  ```ts
  Bun.serve({ async fetch() { await Bun.sleep(20); return new Response("ok"); } });
  // "GET /a HTTP/1.1\r\nHost: x\r\n\r\nGET /b ...": no response at all
  ```

  Browsers and HTTP client libraries don't pipeline, so the conformance runner treats
  this backend like Django (behind a proxy) and skips the raw protocol checks; the
  others (431, 501, 413, HEAD) pass.
- One process runs one event loop (one CPU for JavaScript; hashing uses the thread
  pool). `PROCESSES=N` starts N serving processes on one port (`reusePort`; the kernel
  spreads connections), after the parent has applied migrations. `WORKERS` /
  `DB_POOL_SIZE` size the connection pool of each process. Like Django, the rate
  limiter is per process.
