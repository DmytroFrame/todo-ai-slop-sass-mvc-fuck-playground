"""Per-request time accounting for the Server-Timing header (SERVER_TIMING=1)."""

import threading
import time

_local = threading.local()


def reset():
    _local.db = 0.0
    _local.queries = 0
    _local.hash = 0.0


def add_hash(seconds):
    _local.hash = getattr(_local, "hash", 0.0) + seconds


def db_wrapper(execute, sql, params, many, context):
    """connection.execute_wrapper hook: time every query of the request."""
    started = time.perf_counter()
    try:
        return execute(sql, params, many, context)
    finally:
        _local.db = getattr(_local, "db", 0.0) + time.perf_counter() - started
        _local.queries = getattr(_local, "queries", 0) + 1


def header(total_seconds):
    db, hashing = getattr(_local, "db", 0.0), getattr(_local, "hash", 0.0)
    app = max(0.0, total_seconds - db - hashing)
    return (
        f'db;dur={db * 1000:.3f};desc="{getattr(_local, "queries", 0)} queries", '
        f"hash;dur={hashing * 1000:.3f}, app;dur={app * 1000:.3f}, total;dur={total_seconds * 1000:.3f}"
    )
