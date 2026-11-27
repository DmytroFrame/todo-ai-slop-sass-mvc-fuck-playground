"""Passwords, access tokens (HS256 JWT) and random tokens (spec/README.md §1–2)."""

import base64
import functools
import hashlib
import hmac
import json
import secrets
import threading
import time

from argon2 import PasswordHasher, Type
from argon2.exceptions import Argon2Error, InvalidHashError
from django.conf import settings

from . import timing

# ---------------------------------------------------------------- passwords


@functools.cache
def _hasher():
    cfg = settings.TASKLY
    return PasswordHasher(
        time_cost=cfg["ARGON2_ITERATIONS"],
        memory_cost=cfg["ARGON2_MEMORY_KIB"],
        parallelism=cfg["ARGON2_PARALLELISM"],
        hash_len=32,
        salt_len=16,
        type=Type.ID,
    )


@functools.cache
def _hash_slots():
    """Bounds concurrent Argon2 runs: each allocates ARGON2_MEMORY_KIB."""
    return threading.BoundedSemaphore(settings.TASKLY["HASH_CONCURRENCY"])


def hash_password(password):
    """Argon2id PHC string: $argon2id$v=19$m=…,t=…,p=…$salt$hash"""
    started = time.perf_counter()
    try:
        with _hash_slots():
            return _hasher().hash(password)
    finally:
        timing.add_hash(time.perf_counter() - started)


def _verify_pbkdf2(password, encoded):
    """Legacy Django format: pbkdf2_sha256$<iterations>$<salt>$<base64 hash>."""
    parts = encoded.split("$")
    if len(parts) != 4:
        return False
    _, iterations, salt, expected = parts
    if not iterations.isdigit() or not 1 <= int(iterations) <= 100_000_000:
        return False
    derived = hashlib.pbkdf2_hmac("sha256", password.encode(), salt.encode(), int(iterations), 32)
    return hmac.compare_digest(base64.b64encode(derived).decode(), expected)


def verify_password(password, encoded):
    """Returns (valid, needs_rehash)."""
    started = time.perf_counter()
    try:
        with _hash_slots():
            return _verify(password, encoded)
    finally:
        timing.add_hash(time.perf_counter() - started)


def _verify(password, encoded):
    if encoded.startswith("pbkdf2_sha256$"):
        return _verify_pbkdf2(password, encoded), True
    if not encoded.startswith("$argon2id$"):
        return False, False
    try:
        _hasher().verify(encoded, password)
    except (Argon2Error, InvalidHashError, ValueError):
        return False, False
    try:
        return True, _hasher().check_needs_rehash(encoded)
    except (InvalidHashError, ValueError):
        return True, True


@functools.cache
def dummy_hash():
    """A real hash of a throwaway password: login spends the same work for unknown emails."""
    return hash_password("not-a-real-password")


# ------------------------------------------------------------------ tokens


def random_token(prefix=""):
    """prefix + base64url (unpadded) of 32 random bytes."""
    return prefix + base64.urlsafe_b64encode(secrets.token_bytes(32)).rstrip(b"=").decode()


def sha256_hex(value):
    return hashlib.sha256(value.encode()).hexdigest()


# --------------------------------------------------------------------- JWT


def _b64url(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def _b64url_decode(text):
    if not text or any(c not in "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_" for c in text):
        raise ValueError("invalid base64url")
    return base64.urlsafe_b64decode(text + "=" * (-len(text) % 4))


_HEADER = _b64url(json.dumps({"alg": "HS256", "typ": "JWT"}, separators=(",", ":")).encode())


def sign_access_token(user_id, session_id, now=None, ttl=None):
    now = int(now if now is not None else time.time())
    ttl = ttl if ttl is not None else settings.TASKLY["ACCESS_TOKEN_TTL"]
    claims = {"sub": str(user_id), "sid": str(session_id), "iat": now, "exp": now + ttl, "typ": "access"}
    signing_input = f"{_HEADER}.{_b64url(json.dumps(claims, separators=(',', ':')).encode())}"
    signature = hmac.new(settings.JWT_SECRET.encode(), signing_input.encode(), hashlib.sha256).digest()
    return f"{signing_input}.{_b64url(signature)}"


def verify_access_token(token, now=None):
    """Returns (user_id, session_id) or None. Only alg=HS256 is accepted."""
    if not token or len(token) > 4096 or token.count(".") != 2:
        return None
    header_b64, payload_b64, signature_b64 = token.split(".")
    try:
        # Authenticate before parsing anything the client controls.
        signature = _b64url_decode(signature_b64)
        expected = hmac.new(
            settings.JWT_SECRET.encode(), f"{header_b64}.{payload_b64}".encode(), hashlib.sha256
        ).digest()
        if not hmac.compare_digest(signature, expected):
            return None
        header = json.loads(_b64url_decode(header_b64))
        claims = json.loads(_b64url_decode(payload_b64))
    except (ValueError, UnicodeDecodeError):
        return None
    if not isinstance(header, dict) or header.get("alg") != "HS256" or not isinstance(claims, dict):
        return None
    sub, sid, exp = claims.get("sub"), claims.get("sid"), claims.get("exp")
    if claims.get("typ") != "access" or not isinstance(exp, int) or isinstance(exp, bool):
        return None
    if exp <= int(now if now is not None else time.time()):
        return None
    if not (isinstance(sub, str) and sub.isdigit() and isinstance(sid, str) and sid.isdigit()):
        return None
    return int(sub), int(sid)
