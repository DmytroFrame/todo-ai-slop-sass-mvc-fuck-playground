# Taskly backend in Django

A conformant implementation of the [Taskly standard](../../spec/README.md) in plain
Django (no DRF): a JSON API over the shared schema. Interchangeable with the C and
Rust backends on the same database, and the only one that also runs on **SQLite**.

| Concern | Choice |
|---|---|
| HTTP | Django views + one middleware, served by gunicorn (1 process, threads) |
| Database | PostgreSQL (psycopg 3) or SQLite; ORM models with `managed = False` over the spec tables |
| Migrations | `spec/db/migrations/<postgres|sqlite>` via `api/migrator.py`; Django migrations are not used |
| Passwords | Argon2id (`argon2-cffi`); legacy PBKDF2 verify |
| Tokens | HS256 JWT on the standard library (`hmac`, `hashlib`) |
| Email | smtplib in a background thread, or console |

## Run

```bash
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
set -a; . ../../deploy/backend.env; set +a     # see deploy/backend.env.example
# DATABASE_URL=postgresql://…  or  sqlite:////absolute/path/taskly.sqlite3
bin/taskly-api migrate
bin/taskly-api make-admin you@example.com
bin/taskly-api serve
```

`bin/taskly-api` is the standard CLI (spec/README.md §7). `serve` runs gunicorn with
one process and `WORKERS` threads, because the rate limiter lives in memory; to
scale out, move it to a shared store first. Migrations are read from `../../spec`
(override with `TASKLY_SPEC_DIR`).

Docker, from the repository root: `docker compose up --build api-django`.

## Tests

```bash
DEBUG=1 .venv/bin/python manage.py test api           # unit tests (no database)
python3 ../../spec/conformance/run.py django          # PostgreSQL
python3 ../../spec/conformance/run.py django --db sqlite
```

The raw-HTTP protocol checks of the conformance suite are skipped: gunicorn (or the
reverse proxy in front of it) owns the HTTP layer.

## Layout

```
bin/taskly-api            CLI: migrate | serve | make-admin
taskly/settings.py        configuration from the shared environment variables
taskly/urls.py            the routes of spec/api/openapi.yaml
api/middleware.py         JSON errors, body limit, security headers, CORS, request log, 405s
api/auth.py               authentication decorators, sessions, refresh cookie
api/security.py           Argon2id, PBKDF2, HS256 JWT, tokens
api/views/                auth, sessions + admin, account, todos, serializers
api/models.py             unmanaged models over the spec schema
api/migrator.py           spec migration runner (PostgreSQL and SQLite)
api/validation.py, services.py (plans, rate limiter, email)
api/tests/                unit tests
```
