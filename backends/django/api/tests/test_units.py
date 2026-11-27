"""Unit tests without a database: passwords, JWT, validation, rate limiting."""

import base64
import json
import time

from django.test import SimpleTestCase, override_settings

from api import security, validation
from api.services import RateLimiter

# From `openssl kdf … ARGON2ID` (password "password", salt "somesaltsomesalt"); the C and
# Rust backends check the same vector, so all three write interchangeable hashes.
OPENSSL_ARGON2 = "$argon2id$v=19$m=19456,t=2,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV+9ZxztmHFTdb7J0WQsnj2V8bZaqyPptE"
DJANGO_PBKDF2 = "pbkdf2_sha256$1000$fixedsalt123$YbusbZu8NpGqRFJAQDmlZLfWEDrLPIZul0i4KoCxvqk="
SPEC_COST = {"ARGON2_MEMORY_KIB": 19456, "ARGON2_ITERATIONS": 2, "ARGON2_PARALLELISM": 1}


def taskly(**overrides):
    from django.conf import settings

    return override_settings(TASKLY={**settings.TASKLY, **overrides})


class PasswordTests(SimpleTestCase):
    def setUp(self):
        security._hasher.cache_clear()

    def tearDown(self):
        security._hasher.cache_clear()

    def test_openssl_reference_vector(self):
        with taskly(**SPEC_COST):
            self.assertEqual(security.verify_password("password", OPENSSL_ARGON2), (True, False))
            self.assertEqual(security.verify_password("Password", OPENSSL_ARGON2), (False, False))

    def test_roundtrip_and_rehash(self):
        with taskly(ARGON2_MEMORY_KIB=64, ARGON2_ITERATIONS=1, ARGON2_PARALLELISM=1):
            encoded = security.hash_password("s3cret-pass")
            self.assertTrue(encoded.startswith("$argon2id$v=19$m=64,t=1,p=1$"))
            self.assertEqual(security.verify_password("s3cret-pass", encoded), (True, False))
            self.assertEqual(security.verify_password("s3cret-pass", OPENSSL_ARGON2), (False, False))
            self.assertEqual(security.verify_password("password", OPENSSL_ARGON2), (True, True))

    def test_legacy_pbkdf2(self):
        self.assertEqual(security.verify_password("correct horse battery", DJANGO_PBKDF2), (True, True))
        self.assertFalse(security.verify_password("wrong", DJANGO_PBKDF2)[0])

    def test_garbage(self):
        for bad in ("", "garbage", "md5$1$a$b", "pbkdf2_sha256$0$s$h", "$argon2id$nope", "$argon2i$v=19$x"):
            self.assertFalse(security.verify_password("x", bad)[0], bad)


class JwtTests(SimpleTestCase):
    def test_roundtrip_and_claims(self):
        now = int(time.time())
        token = security.sign_access_token(42, 7, now=now, ttl=60)
        self.assertEqual(security.verify_access_token(token), (42, 7))
        payload = json.loads(base64.urlsafe_b64decode(token.split(".")[1] + "=="))
        self.assertEqual(payload, {"sub": "42", "sid": "7", "iat": now, "exp": now + 60, "typ": "access"})

    def test_rejects_expired_tampered_and_alg_none(self):
        self.assertIsNone(security.verify_access_token(security.sign_access_token(1, 1, now=0, ttl=60)))
        head, payload, sig = security.sign_access_token(1, 1).split(".")
        forged = base64.urlsafe_b64encode(json.dumps(
            {"sub": "2", "sid": "1", "iat": 0, "exp": int(time.time()) + 60, "typ": "access"}).encode()).rstrip(b"=")
        self.assertIsNone(security.verify_access_token(f"{head}.{forged.decode()}.{sig}"))
        none = base64.urlsafe_b64encode(b'{"alg":"none"}').rstrip(b"=").decode()
        self.assertIsNone(security.verify_access_token(f"{none}.{payload}."))
        for bad in ("", "a.b", "a.b.c", "a.b.c.d"):
            self.assertIsNone(security.verify_access_token(bad))


class ValidationTests(SimpleTestCase):
    def test_email(self):
        self.assertEqual(validation.email("  Alice@Example.COM "), "alice@example.com")
        for bad in ("no-at-sign", "a@b", "a b@example.com", "a@@example.com", "@example.com", "a@example..com"):
            with self.assertRaises(validation.ValidationError, msg=bad):
                validation.email(bad)

    def test_password(self):
        for bad, email in (("short", None), ("1234567890", None), ("PassWord", None),
                           ("xxalicexx99", "alice@example.com")):
            with self.assertRaises(validation.ValidationError, msg=bad):
                validation.password(bad, email)
        validation.password("Sup3r-secret-pass", "alice@example.com")

    def test_date(self):
        self.assertTrue(validation.date("2024-02-29"))
        for bad in ("2023-02-29", "2024-13-01", "2024-1-01", "abcd-ef-gh", "0000-01-01"):
            self.assertFalse(validation.date(bad), bad)


class RateLimitTests(SimpleTestCase):
    def test_fixed_window(self):
        limiter = RateLimiter()
        for _ in range(3):
            self.assertIsNone(limiter.check("a", 3, now=120))
        self.assertEqual(limiter.check("a", 3, now=130), 50)
        self.assertIsNone(limiter.check("b", 3, now=130))
        self.assertIsNone(limiter.check("a", 3, now=180))
