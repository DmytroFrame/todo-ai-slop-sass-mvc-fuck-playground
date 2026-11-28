"""Reads from replicas (DATABASE_READ_URL), as in spec/README.md "Read replicas".

GET/HEAD requests read from the "replica" database until they write; everything
else uses "default" (the primary), and so does authentication. After a user writes,
their reads stay on the primary for READ_AFTER_WRITE_SECONDS, so they see their own
changes.
"""

import contextlib
import threading
import time

from django.conf import settings
from django.db import connections

_local = threading.local()
# user id -> unix time of the last write; per process, like the rate limiter.
_last_write = {}


def enabled():
    return "replica" in settings.DATABASES


def start(request):
    _local.reading = enabled() and request.method in ("GET", "HEAD")


def reading():
    return getattr(_local, "reading", False)


def use_primary():
    _local.reading = False


@contextlib.contextmanager
def primary():
    """Read from the primary inside the block, then go back to what the request had."""
    was = reading()
    _local.reading = False
    try:
        yield
    finally:
        _local.reading = was


def note_user(request, user):
    """Called once the request's user is known."""
    if not enabled():
        return
    if request.method in ("GET", "HEAD"):
        if time.time() - _last_write.get(user.id, 0) < settings.TASKLY["READ_AFTER_WRITE_SECONDS"]:
            use_primary()
    else:
        _last_write[user.id] = time.time()
        if len(_last_write) > 100_000:  # forget old entries now and then
            cutoff = time.time() - settings.TASKLY["READ_AFTER_WRITE_SECONDS"]
            for uid, at in list(_last_write.items()):
                if at < cutoff:
                    _last_write.pop(uid, None)


class Router:
    def db_for_read(self, model, **hints):
        # Inside a transaction on the primary, keep reading there.
        if reading() and not connections["default"].in_atomic_block:
            return "replica"
        return "default"

    def db_for_write(self, model, **hints):
        use_primary()  # a request that writes reads its own writes afterwards
        return "default"

    def allow_relation(self, obj1, obj2, **hints):
        return True  # same data on both

    def allow_migrate(self, db, app_label, **hints):
        return db == "default"
