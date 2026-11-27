-- Taskly schema, version 1 (SQLite 3.37+).
-- Mirrors ../postgres/0001_initial.sql; spec/db/check_parity.py verifies they match.
-- Booleans are INTEGER 0/1. Timestamps are TEXT 'YYYY-MM-DD HH:MM:SS[.fff…]' in UTC
-- (the format of SQLite's own date functions); dates are TEXT 'YYYY-MM-DD'.
-- Connections must enable foreign keys: PRAGMA foreign_keys = ON.

CREATE TABLE users (
    id              INTEGER PRIMARY KEY AUTOINCREMENT,
    email           TEXT NOT NULL UNIQUE
                    CHECK (email = lower(email) AND length(email) BETWEEN 3 AND 254),
    password_hash   TEXT NOT NULL,
    full_name       TEXT NOT NULL DEFAULT '' CHECK (length(full_name) <= 150),
    email_verified  INTEGER NOT NULL DEFAULT 0 CHECK (email_verified IN (0, 1)),
    plan            TEXT NOT NULL DEFAULT 'free' CHECK (plan IN ('free', 'pro')),
    is_admin        INTEGER NOT NULL DEFAULT 0 CHECK (is_admin IN (0, 1)),
    is_active       INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at      TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')),
    last_login_at   TEXT
) STRICT;

-- One row per signed-in device. Deleted when the session ends.
CREATE TABLE sessions (
    id                           INTEGER PRIMARY KEY AUTOINCREMENT,
    user_id                      INTEGER NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    refresh_token_hash           TEXT NOT NULL UNIQUE CHECK (length(refresh_token_hash) = 64),
    previous_refresh_token_hash  TEXT CHECK (length(previous_refresh_token_hash) = 64),
    user_agent                   TEXT NOT NULL DEFAULT '',
    ip                           TEXT NOT NULL DEFAULT '',
    created_at                   TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')),
    last_used_at                 TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now'))
) STRICT;
CREATE INDEX sessions_user_last_used_idx ON sessions (user_id, last_used_at);
CREATE INDEX sessions_previous_hash_idx ON sessions (previous_refresh_token_hash);
CREATE INDEX sessions_last_used_idx ON sessions (last_used_at);

CREATE TABLE api_tokens (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    user_id       INTEGER NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    name          TEXT NOT NULL CHECK (length(name) BETWEEN 1 AND 100),
    key_hash      TEXT NOT NULL UNIQUE CHECK (length(key_hash) = 64),
    key_prefix    TEXT NOT NULL,
    created_at    TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')),
    last_used_at  TEXT
) STRICT;
CREATE INDEX api_tokens_user_idx ON api_tokens (user_id);

CREATE TABLE email_tokens (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    user_id     INTEGER NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    purpose     TEXT NOT NULL CHECK (purpose IN ('verify_email', 'password_reset')),
    token_hash  TEXT NOT NULL UNIQUE CHECK (length(token_hash) = 64),
    expires_at  TEXT NOT NULL,
    used_at     TEXT,
    created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now'))
) STRICT;
CREATE INDEX email_tokens_user_purpose_idx ON email_tokens (user_id, purpose, created_at);

CREATE TABLE todos (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    owner_id      INTEGER NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    title         TEXT NOT NULL CHECK (length(title) BETWEEN 1 AND 200),
    notes         TEXT NOT NULL DEFAULT '' CHECK (length(notes) <= 10000),
    priority      INTEGER NOT NULL DEFAULT 2 CHECK (priority BETWEEN 1 AND 3),
    due_date      TEXT CHECK (due_date IS NULL OR date(due_date) = due_date),
    is_done       INTEGER NOT NULL DEFAULT 0 CHECK (is_done IN (0, 1)),
    completed_at  TEXT,
    created_at    TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')),
    updated_at    TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now'))
) STRICT;
CREATE INDEX todos_owner_done_idx ON todos (owner_id, is_done);
