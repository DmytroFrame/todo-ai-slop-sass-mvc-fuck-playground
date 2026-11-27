#!/usr/bin/env python3
"""Seed data for the load test, printed as SQL valid on PostgreSQL and SQLite.

    python3 seed.py --users 6500 | psql …        (after `taskly-api migrate`)

User n (1-based) is u<n>@load.test with password PASSWORD; ids follow insertion
order on a fresh database, so user n has id n. Every user gets:
  - ~25 todos (some done, some with notes and due dates),
  - an API token tk_… (api_token(n)) and a browser session whose refresh token
    is refresh_token(n), so virtual users start signed in without a login storm,
  - two more sessions (other devices) for realistic session lists.
Users with n % 100 in ADMIN_SLOTS are admins; every fifth user is on Pro.
The k6 script derives the same tokens (k6/taskly.js).
"""

import argparse
import base64
import hashlib
import random
import sys

PASSWORD = "Load-test-pass-2026"
# Argon2id (m=19456, t=2, p=1) of PASSWORD: seeding must not spend hours hashing.
PASSWORD_HASH = "$argon2id$v=19$m=19456,t=2,p=1$/VOxOdZlWOmgzgmTWJkD0w$vH7bP0edt4we+xSrP82J5gOx69S6bUE1pDBcF9fANWE"
ADMIN_SLOTS = (92, 93)
BATCH = 500

WORDS = (
    "invoice report deploy review call email draft budget plan release fix test "
    "design meeting backup refactor docs onboarding sprint retro roadmap audit "
    "migrate upgrade cleanup research prototype benchmark interview offsite"
).split()


def b64url(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def refresh_token(n):
    return "rt_" + b64url(hashlib.sha256(f"load-refresh-{n}".encode()).digest())


def api_token(n):
    return "tk_" + b64url(hashlib.sha256(f"load-api-{n}".encode()).digest())


def sha256_hex(text):
    return hashlib.sha256(text.encode()).hexdigest()


def q(text):
    return "'" + text.replace("'", "''") + "'"


def inserts(table, columns, rows):
    for start in range(0, len(rows), BATCH):
        values = ",\n".join("(" + ", ".join(row) + ")" for row in rows[start : start + BATCH])
        yield f"INSERT INTO {table} ({', '.join(columns)}) VALUES\n{values};"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--users", type=int, default=6500)
    parser.add_argument("--todos", type=int, default=25, help="average per user")
    args = parser.parse_args()
    rng = random.Random(2026)
    out = sys.stdout

    out.write("BEGIN;\n")
    users = [
        (
            q(f"u{n}@load.test"),
            q(PASSWORD_HASH),
            q(f"Load User {n}"),
            "TRUE",
            q("pro" if n % 5 == 0 else "free"),
            "TRUE" if n % 100 in ADMIN_SLOTS else "FALSE",
        )
        for n in range(1, args.users + 1)
    ]
    cols = ("email", "password_hash", "full_name", "email_verified", "plan", "is_admin")
    for stmt in inserts("users", cols, users):
        out.write(stmt + "\n")

    sessions, tokens, todos = [], [], []
    for n in range(1, args.users + 1):
        sessions.append((str(n), q(sha256_hex(refresh_token(n))), q("k6 seeded browser"), q("10.0.0.1")))
        for device in ("phone", "laptop"):
            sessions.append((str(n), q(sha256_hex(f"other-{device}-{n}")), q(f"seeded {device}"), q("10.0.0.2")))
        key = api_token(n)
        tokens.append((str(n), q("load script"), q(sha256_hex(key)), q(key[:10])))
        # Free users stay well below the 50-task limit while the test adds and deletes tasks.
        count = rng.randint(args.todos // 2, args.todos * 3 // 2)
        for i in range(min(count, 35) if n % 5 else count):
            done = rng.random() < 0.4
            title = f"{rng.choice(WORDS).capitalize()} {rng.choice(WORDS)} #{i}"
            notes = " ".join(rng.choices(WORDS, k=rng.randint(0, 30)))
            due = f"'2026-{rng.randint(10, 12):02d}-{rng.randint(1, 28):02d}'" if rng.random() < 0.5 else "NULL"
            todos.append(
                (
                    str(n),
                    q(title),
                    q(notes),
                    str(rng.randint(1, 3)),
                    due,
                    "TRUE" if done else "FALSE",
                    "CURRENT_TIMESTAMP" if done else "NULL",
                )
            )
    for stmt in inserts("sessions", ("user_id", "refresh_token_hash", "user_agent", "ip"), sessions):
        out.write(stmt + "\n")
    for stmt in inserts("api_tokens", ("user_id", "name", "key_hash", "key_prefix"), tokens):
        out.write(stmt + "\n")
    cols = ("owner_id", "title", "notes", "priority", "due_date", "is_done", "completed_at")
    for stmt in inserts("todos", cols, todos):
        out.write(stmt + "\n")
    out.write("COMMIT;\n")


if __name__ == "__main__":
    main()
