# Taskly web app

Browser client for the Taskly API. It works with **any conformant backend** — C, Rust
or Django in [`../backends`](../backends) — because they all implement one contract,
[`../spec/api/openapi.yaml`](../spec/api/openapi.yaml).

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
- **Refresh token** in an httpOnly `SameSite=Strict` cookie set by the API and
  scoped to `POST /api/v1/auth/refresh` (sent with `X-Requested-With`). JavaScript
  can never read it, and the browser sends it nowhere else.
- `src/api/client.ts` attaches the token, refreshes it shortly before expiry, and on a
  401 refreshes once and retries.
- Refresh tokens are single-use and a replay revokes every session, so refreshes are
  serialized across tabs with the Web Locks API (`src/auth/session.ts`). The e2e test
  "tabs refreshing at the same time…" fails without the lock.
- **Settings → Sessions** lists every signed-in device (from `GET /api/v1/sessions`) and
  ends one, all others, or all. Admins get an **Admin** page with every user and
  session (`/api/v1/admin/*`).
- `src/api/refetch.ts` re-reads server state after mutations without racing a
  still-running first fetch (an e2e run under load caught that race).
- nginx sends a strict Content-Security-Policy (`script-src 'self'`, no inline code),
  which limits what an XSS could do with the short-lived access token.

## Scripts

| Command | What it does |
|---|---|
| `npm run dev` | dev server with HMR |
| `npm run build` | generate API types, type-check, production build to `dist/` |
| `npm test` | unit tests (token refresh logic, i18n completeness and plurals) |
| `npm run lint` / `npm run format` | ESLint (incl. Solid reactivity rules) / Prettier |
| `scripts/e2e.sh <taskly-api executable> <database url>` | build, start that backend, run Playwright |

```bash
npx playwright install chromium   # once
scripts/e2e.sh ../backends/c/build/taskly-api            postgresql://localhost/taskly_c_e2e
scripts/e2e.sh ../backends/rust/target/release/taskly-api postgresql://localhost/taskly_rs_e2e
scripts/e2e.sh ../backends/django/bin/taskly-api          postgresql://localhost/taskly_dj_e2e
```

## Changing the API

1. Edit `../spec/api/openapi.yaml` (and `../spec/conformance`).
2. `npm run gen:api` — TypeScript now flags every call site that no longer matches.
3. Implement the change in every backend; `../spec/conformance/run.py c rust django` checks them.

## Adding a language

Copy `src/i18n/uk.ts`, translate, and register it in `LOCALES` / `DICTIONARIES` in
`src/i18n/index.ts`. TypeScript rejects missing keys, and a unit test checks that
every translation keeps the `{placeholders}` of the English text.

## Layout

```
src/api/          generated schema types, fetch client with auth/refresh, ApiError
src/auth/         session (tokens, cross-tab refresh), login/signup/logout actions
src/features/     auth, todos, account (settings, sessions, plans), admin
src/components/   Layout & route guards, Field, Dialog (native <dialog>), Toasts
src/i18n/         en (source of keys), uk, t()/tp()/formatDate, API message mapping
src/styles/       app.css
e2e/              Playwright specs and helpers
docker/           nginx config (CSP, caching, /api proxy)
```
