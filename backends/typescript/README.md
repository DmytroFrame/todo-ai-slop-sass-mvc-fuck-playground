# Taskly backend in TypeScript: Bun and Node.js, Elysia and Express

A conformant implementation of the [Taskly standard](../../spec/README.md) in
TypeScript. One codebase runs as three backends, so runtimes and frameworks can be
compared on the same code; each serves the same database as the C, Rust and Django
backends, interchangeably.

| Variant | Launcher | Runtime | HTTP | PostgreSQL | SQLite | `PROCESSES` > 1 |
|---|---|---|---|---|---|---|
| **bun-elysia** | `bin/taskly-api` | Bun 1.4 | Elysia on `Bun.serve` | `Bun.SQL` | `bun:sqlite` | child processes, `Bun.serve({ reusePort })` |
| **bun-express** | `bin/taskly-api-bun-express` | Bun 1.4 | Express 5 on Bun's `node:http` | `Bun.SQL` | `bun:sqlite` | `node:cluster` (Bun shares the port with SO_REUSEPORT) |
| **node-express** | `bin/taskly-api-node-express` | Node.js 24 | Express 5 on `node:http` | postgres.js | `node:sqlite` | child processes, `listen({ reusePort })` on Linux; `node:cluster` elsewhere |

```
                 src/runtime/bun-elysia.ts   bun-express.ts        node-express.ts
                         │                         │                     │
 adapter         adapters/elysia.ts ───────── adapters/express.ts ───────┘
 (framework)     Elysia routes + Bun.serve    Express routes, middleware, error handler, node:http
                         │                         │
 shared          http/rules.ts   protocol limits, 404/405/OPTIONS, CORS, security headers,
                                 Server-Timing, trailing slashes, HEAD, client address, log line
                 http/routes.ts  every module's route table
                 runtime/cli.ts  migrate | serve | make-admin, config, migrations, PROCESSES, shutdown
                         │
 modules         modules/<area>/routes.ts   [{ method, path: "/api/v1/todos/:id", handler }]
                                            handler(ctx: Ctx) → Reply { status, headers, body }
                 modules/<area>/service.ts  use cases in SQL
                         │
 database        core/db: Database/Executor, dialect, migrations, replica routing
 drivers         core/db/drivers/bun.ts  (Bun.SQL, bun:sqlite)    — imported by the Bun entry points
                 core/db/drivers/node.ts (postgres.js, node:sqlite) — imported by the Node entry point
```

Modules know nothing about the framework: a handler gets a neutral `Ctx` (method,
path, params, query, headers, the JSON body parsed lazily from the raw text, the
client) and returns a `Reply`; an `ApiError` thrown anywhere becomes one. An adapter
registers the route table with its framework, builds the `Ctx` from its request,
runs `http/rules.ts` around the routes and writes the `Reply`. The Express adapter
is idiomatic Express — `app.get/post/…` routing, middleware, an error handler — so a
benchmark measures Express itself, not a fetch handler wrapped in it.

| Concern | Choice |
|---|---|
| Database | raw SQL, written once with the portable markers of the other backends (`src/core/db/dialect.ts`); one `PgDatabase` over any pooled client and one `SqliteDatabase` (with the transaction gate) over any synchronous connection; the runtime injects the drivers |
| Replicas | `DATABASE_READ_URL`: GET/HEAD read from replicas, a writer's reads stay on the primary (`src/core/db/index.ts`) |
| Migrations | `spec/db/migrations/<engine>`, read at runtime (`TASKLY_SPEC_DIR`), same protocol as the others |
| Passwords | Argon2id via `node:crypto` (16-byte salt, OpenSSL reference vector), PBKDF2 legacy, `HASH_CONCURRENCY` slots |
| Tokens | HS256 JWT and SHA-256 with `node:crypto`, no JWT library |
| Email | console or SMTP (nodemailer), sent in the background |
| Logs | pino, JSON to stderr |
| Tests | `bun test` (unit, both adapters, both SQLite drivers), `spec/conformance` (black box) |

## Layout

```
src/runtime/             entry points (one per variant) and the shared CLI (cli.ts)
src/adapters/            elysia.ts (Elysia + Bun.serve), express.ts (Express 5 + node:http)
src/http/                rules.ts: the cross-cutting HTTP rules; routes.ts: all route tables
src/config.ts            environment → Config, every problem reported at once
src/container.ts         composition root: builds the services and injects them into modules
src/core/                no business logic: db (engines, drivers, dialect, migrations, replica
                         routing), http (Ctx/Route/Reply, body, params, context, rate limit),
                         security (passwords, JWT, tokens), mail, log, plans, validation
src/modules/<domain>/    one folder per area of the API:
  routes.ts              the route table: parse and authorize the request, call the service, reply
  service.ts             the use cases, in SQL, with the database chosen per read/write
  model.ts               rows ↔ JSON and input validation (where the domain has one)
  auth/guard.ts          authentication for the other modules (takes the request headers)
tests/                   unit tests
```

Adding a feature means a module folder (or a route in one) and a line in
`src/http/routes.ts`; every variant serves it. Modules get their dependencies from
the `Container` and talk to each other only through exported functions and types
(`users/repository.ts`, `sessions/service.ts`, `auth/guard.ts`), so a service can be
swapped in one place — e.g. a Redis-backed `RateLimiter` for several instances.
Another framework is one more adapter; another runtime, one more entry point (and
drivers, if it has its own).

## Run

```bash
brew install bun node@24   # Bun builds and tests everything; Node only runs node-express
bun install
set -a; . ../../deploy/backend.env; set +a
bin/taskly-api migrate
bin/taskly-api serve                  # Bun + Elysia
bin/taskly-api-bun-express serve      # Bun + Express
bin/taskly-api-node-express serve     # Node.js + Express
bun test           # unit tests
bunx tsc --noEmit  # type check
```

**Node.js runs a bundle.** `bun run build:node` bundles `src/runtime/node-express.ts`
into `dist/node-express.js` (`bun build --target=node --format=esm --packages=external`:
our code in one file, npm packages imported from `node_modules`).
`bin/taskly-api-node-express` rebuilds it when a source file is newer and Bun is
installed, then runs `node dist/node-express.js`. Node's own type stripping is not
enough: the code uses TypeScript-only syntax (parameter properties) and
extension-less imports. Nothing in the Node bundle imports `bun:*` — the drivers are
injected by the entry point.

Docker, from the repository root:

```bash
docker build -f backends/typescript/Dockerfile .        # Bun image: bin/taskly-api (default)
                                                        #   or bin/taskly-api-bun-express serve
docker build -f backends/typescript/Dockerfile.node .   # node:24 image: bin/taskly-api-node-express
docker compose up --build api-bun
```

Both images run the unit tests while building; the Node image builds the bundle in a
Bun stage and ships only Node, the bundle and the production `node_modules`.

## Notes

- **SQLite**: one connection for the process (JavaScript runs on one thread). A
  transaction spans `await`s, so while one is open the other statements wait for it
  (`src/core/db/sqlite.ts`, shared by `bun:sqlite` and `node:sqlite`); writes are
  serialized anyway by SQLite.
- **Run bun-elysia behind a reverse proxy.** `Bun.serve` (1.4.3 and 1.4.4) sends no
  response to HTTP/1.1 *pipelined* requests when the first one is handled
  asynchronously:

  ```ts
  Bun.serve({ async fetch() { await Bun.sleep(20); return new Response("ok"); } });
  // "GET /a HTTP/1.1\r\nHost: x\r\n\r\nGET /b ...": no response at all
  ```

  Browsers and HTTP client libraries don't pipeline, so the conformance runner treats
  this variant like Django (behind a proxy) and skips the raw protocol checks; the
  others (431, 501, 413, HEAD) pass. (On SQLite the handlers never really wait, and
  the pipelining check passes too.) Bun's `node:http` does not have this bug:
  **bun-express** and **node-express** pass every raw protocol check and can serve
  HTTP directly.
- One process runs one event loop (one CPU for JavaScript; hashing uses the thread
  pool). `PROCESSES=N` starts N serving processes on one port after the parent has
  applied migrations. `WORKERS` / `DB_POOL_SIZE` size the connection pool of each
  process. Like Django, the rate limiter is per process. How the port is shared:
  - bun-elysia: N child processes, `Bun.serve({ reusePort: true })`; the kernel
    spreads connections (Linux).
  - node-express: on Linux N child processes, `server.listen({ reusePort: true })`
    (Node 24); elsewhere libuv answers `ENOTSUP`, so it uses `node:cluster` (the
    primary accepts and hands connections to the workers).
  - bun-express: Bun's `node:http` ignores `listen({ reusePort })` — a second process
    gets `EADDRINUSE` (Bun 1.4.4, Linux and macOS) — but Bun's `node:cluster` shares
    the port with SO_REUSEPORT, so it uses `node:cluster`.
- **postgres.js** 4 lets the server type the parameters (no client-side inference);
  every query here either compares with a column or casts (`@INT`, `@BOOL`, `@DATE`),
  so it behaves like `Bun.SQL`. Both prepare statements; PgBouncer in transaction mode
  needs `max_prepared_statements` (set in `deploy/postgres/pgbouncer.ini`).
