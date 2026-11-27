# Taskly — Todo SaaS on plain Django

Personal task manager built with Django only (no DRF, no allauth, no frontend framework).

**Features**

- Email-based accounts (custom `User` model, no usernames)
- Email verification (signed single-use links, resend with cooldown)
- Password reset & change
- Tasks: priorities, due dates, notes, filters (active / done / overdue), search, pagination
- Plans: Free (50 tasks, 1 API token) and Pro (unlimited, 10 tokens) — switched manually, ready for a payment provider
- REST API with personal Bearer tokens (stored as SHA-256 hashes)
- Account deletion, Django admin, light/dark UI

## Run locally

```bash
cp .env.example .env
docker compose up -d db                 # PostgreSQL on :5432
python -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python manage.py migrate
.venv/bin/python manage.py createsuperuser
.venv/bin/python manage.py runserver
```

Or everything in Docker: `docker compose up --build`.

Emails (verification, password reset) are printed to the console in development.

## Tests

```bash
.venv/bin/python manage.py test                  # against PostgreSQL
DB_ENGINE=sqlite .venv/bin/python manage.py test # without a DB server
```

## API

Create a token in **Settings → API tokens**, then:

```bash
TOKEN=tk_...
curl -H "Authorization: Bearer $TOKEN" localhost:8000/api/v1/todos/?status=active
curl -X POST -H "Authorization: Bearer $TOKEN" -H "Content-Type: application/json" \
     -d '{"title": "Ship it", "priority": "high", "due_date": "2026-12-31"}' \
     localhost:8000/api/v1/todos/
curl -X PATCH -H "Authorization: Bearer $TOKEN" -H "Content-Type: application/json" \
     -d '{"is_done": true}' localhost:8000/api/v1/todos/1/
curl -X DELETE -H "Authorization: Bearer $TOKEN" localhost:8000/api/v1/todos/1/
```

| Method | Path | Notes |
|---|---|---|
| GET | `/api/v1/todos/` | `status=all\|active\|done\|overdue`, `limit` (≤100), `offset` |
| POST | `/api/v1/todos/` | `title`, `notes`, `priority` (`low\|medium\|high`), `due_date`, `is_done` |
| GET / PATCH / DELETE | `/api/v1/todos/<id>/` | PATCH changes only the fields sent |

Errors are JSON: `{"error": "...", "fields": {...}}`; hitting the plan limit returns 403 with `"code": "plan_limit_reached"`.

## Project layout

```
config/      settings (env-driven), root urls, landing page, /healthz
accounts/    User model, plans, API tokens, signup/login/verify/reset/settings/billing
todos/       Todo model, web views, JSON API, plan limits
templates/   Django templates (+ plain-text emails)
static/css/  single stylesheet
```

## Production notes

- Set `DJANGO_DEBUG=0`, a strong `DJANGO_SECRET_KEY`, `DJANGO_ALLOWED_HOSTS`, `DJANGO_CSRF_TRUSTED_ORIGINS`, `SITE_URL` and SMTP settings.
- With `DEBUG` off, HTTPS redirect, secure cookies and HSTS are on; run behind a proxy that sets `X-Forwarded-Proto`.
- The Docker image runs gunicorn; serve `/static/` (from `staticfiles/` after `collectstatic`) via nginx or your CDN.
- Billing: `accounts/plans.py` holds the limits; to charge money, set `user.plan` from your payment provider's webhook instead of the manual switch in `accounts.views.billing`.
