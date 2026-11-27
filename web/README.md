# Taskly web app

Browser client for the Taskly API. It works with **either backend** — C (`../c-api`)
or Rust (`../rs-api`) — because both implement the same contract,
[`../openapi/taskly.yaml`](../openapi/taskly.yaml).

| Concern | Choice |
|---|---|
| UI | SolidJS 1.9 + TypeScript (strict), Vite 8 |
| Routing | `@solidjs/router`, one lazy chunk per page |
| Server state | TanStack Query (cache, background refetch, optimistic updates) |
| API client | `openapi-fetch` with types generated from the OpenAPI contract |
| i18n | Ukrainian + English, plain typed dictionaries, `Intl.PluralRules` |
| Styling | one CSS file with design tokens, light/dark via `prefers-color-scheme` |
| Tests | Vitest (logic), Playwright (browser e2e against a real backend) |

Why Solid 1.9 and not 2.0: 2.0 shipped in November 2026 and the Vite plugin and
TanStack Query don't support it yet. Upgrade once they do.

## Run

```bash
npm install
API_TARGET=http://localhost:8080 npm run dev     # C backend; use :8081 for Rust in docker compose
```

`npm run dev` regenerates `src/api/schema.d.ts` from the OpenAPI file, then starts
Vite on <http://localhost:3000>. Vite proxies `/api` to `API_TARGET`, so the app and
the API share one origin (no CORS, and the session cookie just works).

Production: `docker compose up --build ui` from the repository root serves the
built app with nginx on <http://localhost:3000> and proxies `/api` to `API_UPSTREAM`
(`api-rs:8080` by default, or `api-c:8080`).

## Sessions

- **Access token** (JWT, 15 min) in `localStorage`, so a reload renders instantly.
- **Refresh token** in an httpOnly `SameSite=Strict` cookie set by the API
  (`X-Session-Mode: cookie`). JavaScript can never read it.
- `src/api/client.ts` attaches the token, refreshes it shortly before expiry, and on a
  401 refreshes once and retries.
- Refresh tokens are single-use and a replay revokes every session, so refreshes are
  serialized across tabs with the Web Locks API (`src/auth/session.ts`). The e2e test
  "tabs refreshing at the same time…" fails without the lock.
- nginx sends a strict Content-Security-Policy (`script-src 'self'`, no inline code),
  which limits what an XSS could do with the short-lived access token.

## Scripts

| Command | What it does |
|---|---|
| `npm run dev` | dev server with HMR |
| `npm run build` | generate API types, type-check, production build to `dist/` |
| `npm test` | unit tests (token refresh logic, i18n completeness and plurals) |
| `npm run lint` / `npm run format` | ESLint (incl. Solid reactivity rules) / Prettier |
| `scripts/e2e.sh <taskly-api binary> <postgres url>` | build, start that backend, run Playwright |

```bash
npx playwright install chromium   # once
scripts/e2e.sh ../c-api/build/taskly-api      postgresql://localhost/taskly_c_e2e
scripts/e2e.sh ../rs-api/target/release/taskly-api postgresql://localhost/taskly_rs_e2e
```

## Changing the API

1. Edit `../openapi/taskly.yaml`.
2. `npm run gen:api` — TypeScript now flags every call site that no longer matches.
3. Implement the change in both backends; `../c-api/tests/integration_test.py` checks both.

## Adding a language

Copy `src/i18n/uk.ts`, translate, and register it in `LOCALES` / `DICTIONARIES` in
`src/i18n/index.ts`. TypeScript rejects missing keys, and a unit test checks that
every translation keeps the `{placeholders}` of the English text.

## Layout

```
src/api/          generated schema types, fetch client with auth/refresh, ApiError
src/auth/         session (tokens, cross-tab refresh), login/signup/logout actions
src/features/     auth, todos, account pages (+ their queries/mutations)
src/components/   Layout & route guards, Field, Dialog (native <dialog>), Toasts
src/i18n/         en (source of keys), uk, t()/tp()/formatDate, API message mapping
src/styles/       app.css
e2e/              Playwright specs and helpers
docker/           nginx config (CSP, caching, /api proxy)
```
