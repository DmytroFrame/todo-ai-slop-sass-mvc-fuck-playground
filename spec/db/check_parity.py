#!/usr/bin/env python3
"""
Check that the PostgreSQL and SQLite migrations describe the same schema.

    python3 spec/db/check_parity.py postgresql://localhost/taskly_parity_test

Applies both migration sets to scratch databases (the PostgreSQL one is dropped and
recreated, so its name must end in "_test"), introspects them and compares tables,
columns, nullability, defaults (presence), primary keys, unique columns, foreign
keys and index names. Needs `psql` on PATH; SQLite comes with Python.
"""

import re
import sqlite3
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent / "migrations"


def migration_files(engine):
    files = sorted(p for p in (ROOT / engine).glob("*.sql"))
    for p in files:
        if not re.fullmatch(r"\d{4}_[a-z0-9_]+\.sql", p.name):
            sys.exit(f"bad migration file name: {p}")
    return files


def psql(url, sql):
    out = subprocess.run(
        ["psql", url, "-X", "-q", "-A", "-t", "-F", "\t", "-v", "ON_ERROR_STOP=1", "-c", sql],
        check=True, capture_output=True, text=True,
    ).stdout
    return [line.split("\t") for line in out.splitlines() if line]


def postgres_schema(url):
    admin_url, _, dbname = url.rpartition("/")
    if not dbname.endswith("_test"):
        sys.exit("the PostgreSQL database name must end in _test (it is recreated)")
    psql(f"{admin_url}/postgres", f'DROP DATABASE IF EXISTS "{dbname}"')
    psql(f"{admin_url}/postgres", f'CREATE DATABASE "{dbname}"')
    for f in migration_files("postgres"):
        subprocess.run(["psql", url, "-X", "-q", "-v", "ON_ERROR_STOP=1", "-f", str(f)], check=True)

    schema = {"columns": set(), "pk": set(), "unique": set(), "fk": set(), "indexes": set()}
    for table, column, nullable, default in psql(url, """
        SELECT table_name, column_name, is_nullable, column_default IS NOT NULL OR is_identity = 'YES'
        FROM information_schema.columns WHERE table_schema = 'public'"""):
        schema["columns"].add((table, column, nullable == "YES", default == "t"))
    for table, column, kind in psql(url, """
        SELECT tc.table_name, kcu.column_name, tc.constraint_type
        FROM information_schema.table_constraints tc
        JOIN information_schema.key_column_usage kcu USING (constraint_schema, constraint_name)
        WHERE tc.table_schema = 'public' AND tc.constraint_type IN ('PRIMARY KEY', 'UNIQUE')"""):
        schema["pk" if kind == "PRIMARY KEY" else "unique"].add((table, column))
    for table, column, ref_table, ref_column, on_delete in psql(url, """
        SELECT kcu.table_name, kcu.column_name, ccu.table_name, ccu.column_name, rc.delete_rule
        FROM information_schema.referential_constraints rc
        JOIN information_schema.key_column_usage kcu USING (constraint_schema, constraint_name)
        JOIN information_schema.constraint_column_usage ccu USING (constraint_schema, constraint_name)
        WHERE rc.constraint_schema = 'public'"""):
        schema["fk"].add((table, column, ref_table, ref_column, on_delete))
    for (name,) in psql(url, """
        SELECT indexname FROM pg_indexes WHERE schemaname = 'public'
          AND indexname NOT LIKE '%_pkey' AND indexname NOT LIKE '%_key'"""):
        schema["indexes"].add(name)
    return schema


def sqlite_schema():
    db = sqlite3.connect(":memory:")
    db.execute("PRAGMA foreign_keys = ON")
    for f in migration_files("sqlite"):
        db.executescript(f.read_text())

    schema = {"columns": set(), "pk": set(), "unique": set(), "fk": set(), "indexes": set()}
    tables = [r[0] for r in db.execute(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'")]
    for table in tables:
        for _, column, _, notnull, default, pk in db.execute(f"PRAGMA table_info({table})"):
            schema["columns"].add((table, column, not notnull and not pk, default is not None or pk == 1))
            if pk:
                schema["pk"].add((table, column))
        for _, ref_table, column, ref_column, _, on_delete in (
            row[1:7] for row in db.execute(f"PRAGMA foreign_key_list({table})")
        ):
            schema["fk"].add((table, column, ref_table, ref_column, on_delete))
        for _, name, unique, origin, _ in db.execute(f"PRAGMA index_list({table})"):
            cols = [r[2] for r in db.execute(f"PRAGMA index_info({name})")]
            if origin == "u" and unique and len(cols) == 1:
                schema["unique"].add((table, cols[0]))
            elif origin == "c":
                schema["indexes"].add(name)
    return schema


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    names = {e: [p.name for p in migration_files(e)] for e in ("postgres", "sqlite")}
    if names["postgres"] != names["sqlite"]:
        sys.exit(f"migration files differ:\n  postgres: {names['postgres']}\n  sqlite:   {names['sqlite']}")

    pg, lite = postgres_schema(sys.argv[1]), sqlite_schema()
    problems = []
    for key in pg:
        for item in sorted(pg[key] - lite[key]):
            problems.append(f"{key}: only in PostgreSQL: {item}")
        for item in sorted(lite[key] - pg[key]):
            problems.append(f"{key}: only in SQLite:     {item}")
    if problems:
        print("\n".join(problems))
        sys.exit(1)
    tables = sorted({c[0] for c in pg["columns"]})
    print(f"OK: {len(names['postgres'])} migration(s), {len(tables)} tables ({', '.join(tables)}), "
          f"{len(pg['columns'])} columns, {len(pg['fk'])} foreign keys, {len(pg['indexes'])} indexes match")


if __name__ == "__main__":
    main()
