"""
Django settings for the Taskly backend.

Configuration comes from the environment variables defined in spec/README.md §8
(the same for every backend). This is a JSON API only: no templates, admin,
contrib.auth or Django sessions — users and sessions live in the spec schema.
"""

import os
from pathlib import Path
from urllib.parse import unquote, urlsplit

from django.core.exceptions import ImproperlyConfigured

BASE_DIR = Path(__file__).resolve().parent.parent
SPEC_DIR = Path(os.environ.get("TASKLY_SPEC_DIR", BASE_DIR.parent.parent / "spec"))


def env(name, default=None):
    value = os.environ.get(name)
    return value if value else default


def env_bool(name, default=False):
    value = os.environ.get(name)
    if not value:
        return default
    return value.strip().lower() in {"1", "true", "yes", "on"}


def env_int(name, default, minimum, maximum):
    raw = os.environ.get(name)
    if not raw:
        return default
    try:
        value = int(raw)
    except ValueError:
        raise ImproperlyConfigured(f"{name} must be an integer") from None
    if not minimum <= value <= maximum:
        raise ImproperlyConfigured(f"{name} must be in [{minimum}, {maximum}]")
    return value


def database_from_url(url):
    """postgresql://user:pass@host:port/name or sqlite:////absolute/path.sqlite3"""
    parts = urlsplit(url)
    if parts.scheme == "sqlite":
        return {
            "ENGINE": "django.db.backends.sqlite3",
            "NAME": unquote(parts.path),
            "OPTIONS": {
                # Writers queue instead of failing; IMMEDIATE makes plan-limit checks race-free.
                "transaction_mode": "IMMEDIATE",
                "timeout": 10,
                # journal_size_limit: truncate the WAL after a checkpoint instead of keeping its peak size.
                "init_command": "PRAGMA journal_mode=WAL; PRAGMA busy_timeout=10000; PRAGMA journal_size_limit=67108864;",
            },
        }
    if parts.scheme in ("postgres", "postgresql"):
        return {
            "ENGINE": "django.db.backends.postgresql",
            "NAME": unquote(parts.path.lstrip("/")),
            "USER": unquote(parts.username or ""),
            "PASSWORD": unquote(parts.password or ""),
            "HOST": parts.hostname or "",
            "PORT": str(parts.port or ""),
            "CONN_MAX_AGE": 60,
            "CONN_HEALTH_CHECKS": True,
            # Behind PgBouncer (transaction mode) server-side cursors would break, and the
            # startup "options" are ignored: the servers must default to UTC as well.
            "DISABLE_SERVER_SIDE_CURSORS": True,
            "OPTIONS": {"options": "-c timezone=UTC"},
        }
    raise ImproperlyConfigured("DATABASE_URL must start with postgresql:// or sqlite:///")


DEBUG = env_bool("DEBUG")

JWT_SECRET = env("JWT_SECRET")
if not JWT_SECRET:
    if not DEBUG:
        raise ImproperlyConfigured("JWT_SECRET must be set when DEBUG is off")
    JWT_SECRET = "dev-insecure-jwt-secret-change-me-please-0123456789"
if len(JWT_SECRET) < 32:
    raise ImproperlyConfigured("JWT_SECRET must be at least 32 characters")
# Django's own signing is unused, but it requires a key.
SECRET_KEY = JWT_SECRET

TASKLY = {
    "ACCESS_TOKEN_TTL": env_int("ACCESS_TOKEN_TTL", 900, 30, 24 * 3600),
    "ARGON2_MEMORY_KIB": env_int("ARGON2_MEMORY_KIB", 19456, 8, 4 * 1024 * 1024),
    "ARGON2_ITERATIONS": env_int("ARGON2_ITERATIONS", 2, 1, 100),
    "ARGON2_PARALLELISM": env_int("ARGON2_PARALLELISM", 1, 1, 64),
    "HASH_CONCURRENCY": env_int("HASH_CONCURRENCY", os.cpu_count() or 1, 1, 1024),
    "READ_AFTER_WRITE_SECONDS": env_int("READ_AFTER_WRITE_SECONDS", 2, 0, 3600),
    "COOKIE_SECURE": env_bool("COOKIE_SECURE", not DEBUG),
    "APP_URL": env("APP_URL", "http://localhost:3000").rstrip("/"),
    "SITE_NAME": env("SITE_NAME", "Taskly"),
    "EMAIL_BACKEND": env("EMAIL_BACKEND", "console"),
    "SMTP_URL": env("SMTP_URL"),
    "SMTP_USER": env("SMTP_USER"),
    "SMTP_PASSWORD": env("SMTP_PASSWORD"),
    "SMTP_TLS": env_bool("SMTP_TLS", True),
    "EMAIL_FROM": env("EMAIL_FROM", "noreply@localhost"),
    "AUTH_RATE_LIMIT": env_int("AUTH_RATE_LIMIT", 30, 0, 100_000),
    "TRUST_PROXY": env_bool("TRUST_PROXY"),
    "CORS_ALLOW_ORIGIN": env("CORS_ALLOW_ORIGIN"),
    "MAX_BODY_BYTES": env_int("MAX_BODY_BYTES", 1024 * 1024, 1024, 64 * 1024 * 1024),
    "SERVER_TIMING": env_bool("SERVER_TIMING"),
}
if TASKLY["EMAIL_BACKEND"] not in ("console", "smtp"):
    raise ImproperlyConfigured("EMAIL_BACKEND must be 'console' or 'smtp'")
if TASKLY["EMAIL_BACKEND"] == "smtp" and not TASKLY["SMTP_URL"]:
    raise ImproperlyConfigured("SMTP_URL is required when EMAIL_BACKEND=smtp")

DATABASES = {"default": database_from_url(env("DATABASE_URL", "postgresql://taskly:taskly@localhost:5432/taskly"))}
if env("DATABASE_READ_URL"):
    DATABASES["replica"] = database_from_url(env("DATABASE_READ_URL"))
    if DATABASES["replica"]["ENGINE"] != DATABASES["default"]["ENGINE"] or "sqlite" in DATABASES["default"]["ENGINE"]:
        raise ImproperlyConfigured("DATABASE_READ_URL needs PostgreSQL for both URLs")
    DATABASE_ROUTERS = ["api.replicas.Router"]

ALLOWED_HOSTS = ["*"]  # an API behind a reverse proxy; Host isn't used for anything
INSTALLED_APPS = ["api"]
MIDDLEWARE = ["api.middleware.ApiMiddleware"]
ROOT_URLCONF = "taskly.urls"
WSGI_APPLICATION = "taskly.wsgi.application"
APPEND_SLASH = False
DATA_UPLOAD_MAX_MEMORY_SIZE = TASKLY["MAX_BODY_BYTES"]

USE_TZ = True
TIME_ZONE = "UTC"
USE_I18N = False
DEFAULT_AUTO_FIELD = "django.db.models.BigAutoField"

LOGGING = {
    "version": 1,
    "disable_existing_loggers": False,
    "formatters": {"plain": {"format": "%(asctime)s %(levelname)s %(message)s"}},
    "handlers": {"stderr": {"class": "logging.StreamHandler", "formatter": "plain"}},
    "root": {"handlers": ["stderr"], "level": env("LOG_LEVEL", "INFO").upper()},
}
