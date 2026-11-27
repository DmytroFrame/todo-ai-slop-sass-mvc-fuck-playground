"""
Migration runner for spec/db/migrations/<postgres|sqlite> (protocol in spec/db/schema.md).
Django's own migrations are not used: the spec files are the schema.
"""

import hashlib
import re
import sqlite3
from pathlib import Path

from django.conf import settings
from django.db import connection, transaction

FILE_NAME = re.compile(r"^(\d{4})_([a-z0-9_]+)\.sql$")

BOOKKEEPING = {
    "postgresql": """CREATE TABLE IF NOT EXISTS schema_migrations (
        version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,
        applied_at TIMESTAMPTZ NOT NULL DEFAULT now())""",
    "sqlite": """CREATE TABLE IF NOT EXISTS schema_migrations (
        version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,
        applied_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')))""",
}
ENGINE_DIRS = {"postgresql": "postgres", "sqlite": "sqlite"}


class MigrationError(RuntimeError):
    pass


def migration_files():
    directory = Path(settings.SPEC_DIR) / "db" / "migrations" / ENGINE_DIRS[connection.vendor]
    files = []
    for path in sorted(directory.glob("*.sql")):
        match = FILE_NAME.match(path.name)
        if not match:
            raise MigrationError(f"bad migration file name: {path}")
        files.append((int(match[1]), match[2], path.read_bytes()))
    if not files:
        raise MigrationError(f"no migrations in {directory}")
    return files


def _statements(sql):
    """Split a script into statements (SQLite's cursor runs one at a time; executescript would COMMIT)."""
    buffer = ""
    for line in sql.splitlines(keepends=True):
        buffer += line
        if sqlite3.complete_statement(buffer):
            if buffer.strip().strip(";").strip():
                yield buffer
            buffer = ""
    if buffer.strip() and not all(l.strip().startswith("--") or not l.strip() for l in buffer.splitlines()):
        raise MigrationError("incomplete SQL statement at the end of a migration")


def migrate(log=print):
    """Apply every pending migration in one transaction; fail if an applied file was edited."""
    if connection.vendor not in ENGINE_DIRS:
        raise MigrationError(f"unsupported database: {connection.vendor}")
    files = migration_files()
    with transaction.atomic(), connection.cursor() as cursor:
        if connection.vendor == "postgresql":
            cursor.execute("SELECT pg_advisory_xact_lock(727274)")
        # SQLite: the connection uses BEGIN IMMEDIATE, so concurrent runners wait for this one.
        cursor.execute(BOOKKEEPING[connection.vendor])
        cursor.execute("SELECT version, checksum FROM schema_migrations")
        applied = dict(cursor.fetchall())
        for version, name, raw in files:
            checksum = hashlib.sha256(raw).hexdigest()
            if version in applied:
                if applied[version] != checksum:
                    raise MigrationError(f"migration {version:04d}_{name} was edited after being applied")
                continue
            sql = raw.decode()
            if connection.vendor == "postgresql":
                cursor.execute(sql)  # no parameters: psycopg runs the whole script
            else:
                for statement in _statements(sql):
                    cursor.execute(statement)
            cursor.execute(
                "INSERT INTO schema_migrations (version, name, checksum) VALUES (%s, %s, %s)",
                [version, name, checksum],
            )
            log(f"applied migration {version:04d}_{name}")
