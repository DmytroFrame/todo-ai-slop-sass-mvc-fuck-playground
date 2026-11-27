#!/usr/bin/env python3
"""
Black-box tests for the C API. Starts the server binary against a scratch
PostgreSQL database, reads emails from its console output, and exercises
every endpoint over real HTTP. Standard library only.

    TEST_DATABASE_URL=postgresql://taskly@localhost:5432/taskly_c_test \
        python3 tests/integration_test.py build/taskly-api

The database name must end in "_test": all tables are truncated.
"""

import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.error
import urllib.request

BINARY = None
BASE = None
LOG_PATH = None
PASSWORD = "Sup3r-secret-pass"


def request(method, path, body=None, token=None, headers=None, raw_body=None):
    hdrs = {"Accept": "application/json"}
    data = None
    if body is not None:
        data = json.dumps(body).encode()
        hdrs["Content-Type"] = "application/json"
    if raw_body is not None:
        data = raw_body
    if token:
        hdrs["Authorization"] = f"Bearer {token}"
    hdrs.update(headers or {})
    req = urllib.request.Request(BASE + path, data=data, method=method, headers=hdrs)
    try:
        with urllib.request.urlopen(req, timeout=10) as resp:
            status, raw, rh = resp.status, resp.read(), resp.headers
    except urllib.error.HTTPError as e:
        with e:
            status, raw, rh = e.code, e.read(), e.headers
    payload = json.loads(raw) if raw else None
    return status, payload, rh


def emails():
    with open(LOG_PATH, encoding="utf-8") as f:
        return f.read()


def latest_token(kind, email):
    """Extract the newest ?token= link of the given kind sent to email."""
    pattern = rf"To: <{re.escape(email)}>.*?/{kind}\?token=([A-Za-z0-9_-]+)"
    found = re.findall(pattern, emails(), re.S)
    assert found, f"no {kind} email for {email}"
    return found[-1]


def wait_for_email(kind, email, timeout=5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            return latest_token(kind, email)
        except AssertionError:
            time.sleep(0.05)
    return latest_token(kind, email)


class Base(unittest.TestCase):
    counter = 0

    def new_email(self):
        Base.counter += 1
        return f"user{Base.counter}_{os.getpid()}@example.com"

    def signup(self, email=None, password=PASSWORD, verify=True):
        email = email or self.new_email()
        status, body, _ = request("POST", "/api/v1/auth/signup",
                                  {"email": email, "password": password, "full_name": "Test User"})
        self.assertEqual(status, 201, body)
        if verify:
            token = wait_for_email("verify-email", email)
            status, _, _ = request("POST", "/api/v1/auth/verify-email", {"token": token})
            self.assertEqual(status, 200)
        return email, body


class AuthTests(Base):
    def test_signup_returns_session_and_sends_verification(self):
        email = "MixedCase_%d@Example.com" % os.getpid()
        status, body, _ = request("POST", "/api/v1/auth/signup", {"email": email, "password": PASSWORD})
        self.assertEqual(status, 201, body)
        self.assertEqual(body["user"]["email"], email.lower())
        self.assertFalse(body["user"]["email_verified"])
        self.assertEqual(body["token_type"], "Bearer")
        self.assertTrue(body["refresh_token"].startswith("rt_"))
        wait_for_email("verify-email", email.lower())

    def test_signup_validation(self):
        cases = [
            ({"email": "bad", "password": PASSWORD}, "email"),
            ({"email": self.new_email(), "password": "short"}, "password"),
            ({"email": self.new_email(), "password": "12345678901"}, "password"),
            ({"email": self.new_email()}, "password"),
        ]
        for payload, field in cases:
            status, body, _ = request("POST", "/api/v1/auth/signup", payload)
            self.assertEqual(status, 400, payload)
            self.assertIn(field, body["fields"])

    def test_duplicate_email(self):
        email, _ = self.signup(verify=False)
        status, body, _ = request("POST", "/api/v1/auth/signup", {"email": email.upper(), "password": PASSWORD})
        self.assertEqual(status, 409)
        self.assertIn("email", body["fields"])

    def test_unknown_fields_and_bad_json(self):
        status, body, _ = request("POST", "/api/v1/auth/login", {"email": "a@b.co", "password": "x", "admin": True})
        self.assertEqual(status, 400)
        self.assertEqual(body["fields"], ["admin"])
        status, _, _ = request("POST", "/api/v1/auth/login", raw_body=b"{nope",
                               headers={"Content-Type": "application/json"})
        self.assertEqual(status, 400)
        status, _, _ = request("POST", "/api/v1/auth/login", raw_body=b"{}",
                               headers={"Content-Type": "text/plain"})
        self.assertEqual(status, 415)

    def test_login(self):
        email, _ = self.signup()
        status, body, _ = request("POST", "/api/v1/auth/login", {"email": email.upper(), "password": PASSWORD})
        self.assertEqual(status, 200)
        status, me, _ = request("GET", "/api/v1/me", token=body["access_token"])
        self.assertEqual(status, 200)
        self.assertEqual(me["email"], email)
        self.assertEqual(me["subscription"]["code"], "free")

        for creds in ({"email": email, "password": "wrong-pass"}, {"email": "nobody@example.com", "password": PASSWORD}):
            status, body, _ = request("POST", "/api/v1/auth/login", creds)
            self.assertEqual(status, 401)
            self.assertEqual(body["error"], "Invalid email or password.")

    def test_unverified_user_cannot_use_todos(self):
        _, session = self.signup(verify=False)
        status, body, _ = request("GET", "/api/v1/todos", token=session["access_token"])
        self.assertEqual(status, 403)
        self.assertEqual(body["code"], "email_not_verified")

    def test_verification_token_is_single_use(self):
        email, _ = self.signup(verify=False)
        token = wait_for_email("verify-email", email)
        self.assertEqual(request("POST", "/api/v1/auth/verify-email", {"token": token})[0], 200)
        status, body, _ = request("POST", "/api/v1/auth/verify-email", {"token": token})
        self.assertEqual(status, 400)
        self.assertEqual(body["code"], "invalid_token")

    def test_resend_verification_cooldown(self):
        _, session = self.signup(verify=False)
        status, _, headers = request("POST", "/api/v1/auth/resend-verification", token=session["access_token"])
        self.assertEqual(status, 429)
        self.assertTrue(int(headers["Retry-After"]) > 0)

    def test_refresh_rotation_and_reuse_detection(self):
        _, session = self.signup()
        old_refresh = session["refresh_token"]
        status, new, _ = request("POST", "/api/v1/auth/refresh", {"refresh_token": old_refresh})
        self.assertEqual(status, 200)
        self.assertNotEqual(new["refresh_token"], old_refresh)

        # Replaying the rotated token revokes every session of the user.
        status, _, _ = request("POST", "/api/v1/auth/refresh", {"refresh_token": old_refresh})
        self.assertEqual(status, 401)
        status, _, _ = request("POST", "/api/v1/auth/refresh", {"refresh_token": new["refresh_token"]})
        self.assertEqual(status, 401)
        status, _, _ = request("GET", "/api/v1/me", token=new["access_token"])
        self.assertEqual(status, 401)

    def test_logout(self):
        _, session = self.signup()
        self.assertEqual(request("POST", "/api/v1/auth/logout", {"refresh_token": session["refresh_token"]})[0], 204)
        self.assertEqual(request("POST", "/api/v1/auth/refresh", {"refresh_token": session["refresh_token"]})[0], 401)

    def test_logout_all_invalidates_access_tokens(self):
        _, session = self.signup()
        self.assertEqual(request("POST", "/api/v1/auth/logout-all", token=session["access_token"])[0], 204)
        self.assertEqual(request("GET", "/api/v1/me", token=session["access_token"])[0], 401)

    def test_password_reset_flow(self):
        email, session = self.signup(verify=False)
        status, _, _ = request("POST", "/api/v1/auth/password-reset", {"email": email})
        self.assertEqual(status, 202)
        token = wait_for_email("reset-password", email)

        status, body, _ = request("POST", "/api/v1/auth/password-reset/confirm",
                                  {"token": token, "new_password": "short"})
        self.assertEqual(status, 400)  # invalid password; token was consumed in a rolled-back transaction
        new_password = "An0ther-strong-pass"
        status, _, _ = request("POST", "/api/v1/auth/password-reset/confirm",
                               {"token": token, "new_password": new_password})
        self.assertEqual(status, 204)

        # Old sessions are gone, the new password works and the email counts as verified.
        self.assertEqual(request("GET", "/api/v1/me", token=session["access_token"])[0], 401)
        status, body, _ = request("POST", "/api/v1/auth/login", {"email": email, "password": new_password})
        self.assertEqual(status, 200)
        self.assertTrue(body["user"]["email_verified"])
        # Token can't be reused.
        status, _, _ = request("POST", "/api/v1/auth/password-reset/confirm",
                               {"token": token, "new_password": "Yet-another-pass1"})
        self.assertEqual(status, 400)

    def test_password_reset_unknown_email_looks_the_same(self):
        status, body, _ = request("POST", "/api/v1/auth/password-reset", {"email": "ghost@example.com"})
        self.assertEqual(status, 202)

    def test_tampered_or_garbage_tokens(self):
        _, session = self.signup()
        token = session["access_token"]
        head, payload, sig = token.split(".")
        forged = ".".join([head, payload, sig[:-2] + ("AA" if sig[-2:] != "AA" else "BB")])
        for bad in (forged, "garbage", "a.b.c", ""):
            self.assertEqual(request("GET", "/api/v1/me", token=bad or None)[0], 401)


class AccountTests(Base):
    def setUp(self):
        self.email, session = self.signup()
        self.token = session["access_token"]

    def test_update_profile(self):
        status, body, _ = request("PATCH", "/api/v1/me", {"full_name": "Олена Ковальчук"}, token=self.token)
        self.assertEqual(status, 200)
        self.assertEqual(body["full_name"], "Олена Ковальчук")

    def test_change_password(self):
        status, body, _ = request("POST", "/api/v1/me/password",
                                  {"current_password": "nope", "new_password": "New-pass-12345"}, token=self.token)
        self.assertEqual(status, 400)
        status, body, _ = request("POST", "/api/v1/me/password",
                                  {"current_password": PASSWORD, "new_password": "New-pass-12345"}, token=self.token)
        self.assertEqual(status, 200)
        # Old access token is dead, the new session works.
        self.assertEqual(request("GET", "/api/v1/me", token=self.token)[0], 401)
        self.assertEqual(request("GET", "/api/v1/me", token=body["access_token"])[0], 200)

    def test_plans_and_switch(self):
        status, body, _ = request("GET", "/api/v1/plans")
        self.assertEqual([p["code"] for p in body["plans"]], ["free", "pro"])
        status, body, _ = request("PUT", "/api/v1/me/plan", {"plan": "enterprise"}, token=self.token)
        self.assertEqual(status, 400)
        status, body, _ = request("PUT", "/api/v1/me/plan", {"plan": "pro"}, token=self.token)
        self.assertEqual(status, 200)
        self.assertEqual(body["subscription"]["code"], "pro")

    def test_api_tokens(self):
        status, created, _ = request("POST", "/api/v1/me/tokens", {"name": "CLI"}, token=self.token)
        self.assertEqual(status, 201)
        key = created["key"]
        self.assertTrue(key.startswith("tk_"))
        self.assertEqual(created["prefix"], key[:10])

        # Free plan: only one token.
        status, body, _ = request("POST", "/api/v1/me/tokens", {"name": "second"}, token=self.token)
        self.assertEqual(status, 403)
        self.assertEqual(body["code"], "plan_limit_reached")

        # API token works for todos but not for account management.
        self.assertEqual(request("GET", "/api/v1/todos", token=key)[0], 200)
        self.assertEqual(request("GET", "/api/v1/me", token=key)[0], 401)

        status, body, _ = request("GET", "/api/v1/me/tokens", token=self.token)
        self.assertEqual(len(body["results"]), 1)
        self.assertNotIn("key", body["results"][0])
        self.assertIsNotNone(body["results"][0]["last_used_at"])

        self.assertEqual(request("DELETE", f"/api/v1/me/tokens/{created['id']}", token=self.token)[0], 204)
        self.assertEqual(request("GET", "/api/v1/todos", token=key)[0], 401)

    def test_cannot_delete_other_users_token(self):
        _, other = self.signup()
        _, created, _ = request("POST", "/api/v1/me/tokens", {"name": "theirs"}, token=other["access_token"])
        self.assertEqual(request("DELETE", f"/api/v1/me/tokens/{created['id']}", token=self.token)[0], 404)

    def test_delete_account(self):
        self.assertEqual(request("DELETE", "/api/v1/me", {"password": "wrong"}, token=self.token)[0], 400)
        self.assertEqual(request("DELETE", "/api/v1/me", {"password": PASSWORD}, token=self.token)[0], 204)
        self.assertEqual(request("GET", "/api/v1/me", token=self.token)[0], 401)
        status, _, _ = request("POST", "/api/v1/auth/login", {"email": self.email, "password": PASSWORD})
        self.assertEqual(status, 401)


class TodoTests(Base):
    def setUp(self):
        _, session = self.signup()
        self.token = session["access_token"]

    def create(self, **fields):
        status, body, _ = request("POST", "/api/v1/todos", fields, token=self.token)
        self.assertEqual(status, 201, body)
        return body

    def test_crud(self):
        todo = self.create(title="Write API", priority="high", due_date="2030-01-01", notes="in C")
        self.assertEqual((todo["priority"], todo["due_date"], todo["is_done"]), ("high", "2030-01-01", False))
        self.assertIsNone(todo["completed_at"])

        url = f"/api/v1/todos/{todo['id']}"
        status, body, _ = request("PATCH", url, {"is_done": True}, token=self.token)
        self.assertEqual(status, 200)
        self.assertTrue(body["is_done"])
        self.assertIsNotNone(body["completed_at"])
        self.assertEqual((body["title"], body["priority"], body["notes"]), ("Write API", "high", "in C"))

        status, body, _ = request("PATCH", url, {"is_done": False, "due_date": None}, token=self.token)
        self.assertIsNone(body["completed_at"])
        self.assertIsNone(body["due_date"])

        self.assertEqual(request("GET", url, token=self.token)[1]["id"], todo["id"])
        self.assertEqual(request("DELETE", url, token=self.token)[0], 204)
        self.assertEqual(request("GET", url, token=self.token)[0], 404)

    def test_validation(self):
        bad = [
            {"title": ""},
            {"title": "   "},
            {"title": "x" * 201},
            {"title": "x", "priority": "urgent"},
            {"title": "x", "due_date": "2023-02-30"},
            {"title": "x", "is_done": "yes"},
            {"title": 5},
        ]
        for payload in bad:
            status, body, _ = request("POST", "/api/v1/todos", payload, token=self.token)
            self.assertEqual(status, 400, payload)
        status, body, _ = request("POST", "/api/v1/todos", {"title": "", "priority": "x"}, token=self.token)
        self.assertEqual(set(body["fields"]), {"title", "priority"})

    def test_unicode_title(self):
        todo = self.create(title="Купити молоко 🥛 " + "ї" * 180)
        self.assertTrue(todo["title"].startswith("Купити"))

    def test_filters_search_and_pagination(self):
        self.create(title="Open task")
        done = self.create(title="Closed task", is_done=True)
        self.create(title="Late task", due_date="2000-01-01")
        self.create(title="100% sure_thing")

        def titles(query):
            status, body, _ = request("GET", "/api/v1/todos" + query, token=self.token)
            self.assertEqual(status, 200, body)
            return [t["title"] for t in body["results"]]

        self.assertEqual(titles("?status=done"), ["Closed task"])
        self.assertEqual(titles("?status=overdue"), ["Late task"])
        self.assertEqual(len(titles("?status=all")), 4)
        self.assertNotIn(done["title"], titles("?status=active"))
        self.assertEqual(titles("?q=closed&status=all"), ["Closed task"])
        self.assertEqual(titles("?q=100%25"), ["100% sure_thing"])
        self.assertEqual(titles("?q=%25"), ["100% sure_thing"])  # % is literal, not a wildcard
        self.assertEqual(request("GET", "/api/v1/todos?status=nope", token=self.token)[0], 400)
        self.assertEqual(request("GET", "/api/v1/todos?limit=abc", token=self.token)[0], 400)

        status, body, _ = request("GET", "/api/v1/todos?status=all&limit=2&offset=3", token=self.token)
        self.assertEqual((body["count"], len(body["results"])), (4, 1))

    def test_clear_completed(self):
        self.create(title="a", is_done=True)
        self.create(title="b")
        status, body, _ = request("POST", "/api/v1/todos/clear-completed", token=self.token)
        self.assertEqual(body["deleted"], 1)

    def test_isolation_between_users(self):
        todo = self.create(title="Private")
        _, other = self.signup()
        url = f"/api/v1/todos/{todo['id']}"
        for method in ("GET", "PATCH", "DELETE"):
            body = {"title": "hijack"} if method == "PATCH" else None
            self.assertEqual(request(method, url, body, token=other["access_token"])[0], 404)
        status, body, _ = request("GET", "/api/v1/todos?status=all", token=other["access_token"])
        self.assertEqual(body["count"], 0)

    def test_plan_limit(self):
        for i in range(50):
            self.create(title=f"t{i}")
        status, body, _ = request("POST", "/api/v1/todos", {"title": "over"}, token=self.token)
        self.assertEqual(status, 403)
        self.assertEqual(body["code"], "plan_limit_reached")
        request("PUT", "/api/v1/me/plan", {"plan": "pro"}, token=self.token)
        self.create(title="now allowed")


class ProtocolTests(Base):
    def raw(self, data):
        host, port = BASE.replace("http://", "").split(":")
        with socket.create_connection((host, int(port)), timeout=5) as s:
            s.sendall(data)
            chunks = []
            while True:
                chunk = s.recv(65536)
                if not chunk:
                    break
                chunks.append(chunk)
        return b"".join(chunks).decode(errors="replace")

    def test_not_found_and_method_not_allowed(self):
        self.assertEqual(request("GET", "/nope")[0], 404)
        status, _, headers = request("PUT", "/api/v1/todos")
        self.assertEqual(status, 405)
        self.assertIn("GET", headers["Allow"])

    def test_healthz_and_trailing_slash(self):
        self.assertEqual(request("GET", "/healthz")[1]["status"], "ok")
        self.assertEqual(request("GET", "/api/v1/plans/")[0], 200)

    def test_malformed_requests(self):
        self.assertIn(" 400 ", self.raw(b"GARBAGE\r\n\r\n").split("\r\n")[0])
        self.assertIn(" 501 ", self.raw(b"POST /api/v1/auth/login HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"))
        self.assertIn(" 413 ", self.raw(b"POST /api/v1/auth/login HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n"))
        self.assertIn(" 431 ", self.raw(b"GET / HTTP/1.1\r\nX: " + b"a" * 20000 + b"\r\n\r\n"))

    def test_keep_alive_pipelining(self):
        resp = self.raw(b"GET /healthz HTTP/1.1\r\nHost: x\r\n\r\n"
                        b"GET /api/v1/plans HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
        self.assertEqual(resp.count("HTTP/1.1 200 OK"), 2)

    def test_head_has_no_body(self):
        resp = self.raw(b"HEAD /healthz HTTP/1.1\r\nConnection: close\r\n\r\n")
        self.assertTrue(resp.startswith("HTTP/1.1 200"))
        self.assertTrue(resp.endswith("\r\n\r\n"))

    def test_security_headers(self):
        _, _, headers = request("GET", "/healthz")
        self.assertEqual(headers["X-Content-Type-Options"], "nosniff")
        self.assertEqual(headers["Cache-Control"], "no-store")


class CookieSessionTests(Base):
    """Browser mode: `X-Session-Mode: cookie` moves the refresh token into an httpOnly cookie."""

    MODE = {"X-Session-Mode": "cookie"}

    @staticmethod
    def session_cookie(headers):
        for raw in headers.get_all("Set-Cookie") or []:
            if raw.startswith("taskly_refresh="):
                return raw
        return None

    @staticmethod
    def cookie_value(set_cookie):
        return set_cookie.split(";", 1)[0].split("=", 1)[1]

    def login_cookie(self):
        email, _ = self.signup()
        status, body, headers = request("POST", "/api/v1/auth/login", {"email": email, "password": PASSWORD},
                                        headers=self.MODE)
        self.assertEqual(status, 200)
        return body, self.session_cookie(headers)

    def test_login_sets_strict_httponly_cookie(self):
        body, set_cookie = self.login_cookie()
        self.assertNotIn("refresh_token", body)
        self.assertIn("access_token", body)
        attrs = [a.strip().lower() for a in set_cookie.split(";")]
        for required in ("httponly", "samesite=strict", "path=/api/v1/auth"):
            self.assertIn(required, attrs)
        self.assertTrue(self.cookie_value(set_cookie).startswith("rt_"))

    def test_signup_in_cookie_mode(self):
        status, body, headers = request("POST", "/api/v1/auth/signup",
                                        {"email": self.new_email(), "password": PASSWORD}, headers=self.MODE)
        self.assertEqual(status, 201)
        self.assertNotIn("refresh_token", body)
        self.assertIsNotNone(self.session_cookie(headers))

    def test_refresh_rotates_cookie(self):
        _, set_cookie = self.login_cookie()
        cookie = "taskly_refresh=" + self.cookie_value(set_cookie)
        status, body, headers = request("POST", "/api/v1/auth/refresh", headers={**self.MODE, "Cookie": cookie})
        self.assertEqual(status, 200)
        self.assertNotIn("refresh_token", body)
        new_cookie = self.session_cookie(headers)
        self.assertNotEqual(self.cookie_value(new_cookie), self.cookie_value(set_cookie))
        self.assertEqual(request("GET", "/api/v1/me", token=body["access_token"])[0], 200)

        # Replaying the old cookie is reuse: 401, cookie expired, every session revoked.
        status, _, headers = request("POST", "/api/v1/auth/refresh", headers={**self.MODE, "Cookie": cookie})
        self.assertEqual(status, 401)
        self.assertIn("max-age=0", self.session_cookie(headers).lower())

    def test_cookie_ignored_without_mode_header(self):
        """CSRF defence: a cross-site form can't add X-Session-Mode, so the cookie alone is useless."""
        _, set_cookie = self.login_cookie()
        cookie = "taskly_refresh=" + self.cookie_value(set_cookie)
        status, body, _ = request("POST", "/api/v1/auth/refresh", headers={"Cookie": cookie})
        self.assertEqual(status, 400)
        self.assertIn("refresh_token", body["fields"])

    def test_missing_cookie_in_cookie_mode(self):
        self.assertEqual(request("POST", "/api/v1/auth/refresh", headers=self.MODE)[0], 401)

    def test_logout_clears_cookie(self):
        _, set_cookie = self.login_cookie()
        cookie = "taskly_refresh=" + self.cookie_value(set_cookie)
        status, _, headers = request("POST", "/api/v1/auth/logout", headers={**self.MODE, "Cookie": cookie})
        self.assertEqual(status, 204)
        self.assertIn("max-age=0", self.session_cookie(headers).lower())
        self.assertEqual(request("POST", "/api/v1/auth/refresh", headers={**self.MODE, "Cookie": cookie})[0], 401)

    def test_password_change_sets_new_cookie(self):
        body, _ = self.login_cookie()
        status, new, headers = request("POST", "/api/v1/me/password",
                                       {"current_password": PASSWORD, "new_password": "New-pass-12345"},
                                       token=body["access_token"], headers=self.MODE)
        self.assertEqual(status, 200)
        self.assertNotIn("refresh_token", new)
        self.assertIsNotNone(self.session_cookie(headers))


class RateLimitTest(Base):
    """Runs last (alphabetical order is not guaranteed, so it uses its own client IP)."""

    def test_auth_rate_limit(self):
        hdr = {"X-Forwarded-For": "203.0.113.77"}
        statuses = [request("POST", "/api/v1/auth/login", {"email": "x@example.com", "password": "y"},
                            headers=hdr)[0] for _ in range(35)]
        self.assertIn(429, statuses)
        self.assertEqual(statuses[0], 401)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    global BINARY, BASE, LOG_PATH
    if len(sys.argv) < 2:
        sys.exit("usage: integration_test.py <path-to-taskly-api> [unittest args]")
    BINARY = sys.argv.pop(1)
    db_url = os.environ.get("TEST_DATABASE_URL", "")
    if not db_url.rstrip("/").split("?")[0].endswith("_test"):
        sys.exit("TEST_DATABASE_URL must point to a database whose name ends in _test")

    port = free_port()
    BASE = f"http://127.0.0.1:{port}"
    log = tempfile.NamedTemporaryFile(prefix="taskly-api-", suffix=".log", delete=False)
    LOG_PATH = log.name
    env = dict(os.environ, DATABASE_URL=db_url, PORT=str(port), HOST="127.0.0.1", DEBUG="1",
               PASSWORD_ITERATIONS="1000", WORKERS="8", TRUST_PROXY="1", AUTH_RATE_LIMIT="30")

    # Fresh schema state: migrate, then truncate data.
    subprocess.run([BINARY, "migrate"], env=env, check=True, stderr=subprocess.DEVNULL)
    subprocess.run(["psql", db_url, "-qc",
                    "TRUNCATE users, refresh_tokens, api_tokens, email_tokens, todos RESTART IDENTITY CASCADE"],
                   check=True)

    server = subprocess.Popen([BINARY, "serve"], env=env, stdout=log, stderr=log)
    try:
        for _ in range(100):
            try:
                if request("GET", "/healthz")[0] == 200:
                    break
            except OSError:
                time.sleep(0.05)
        else:
            sys.exit("server did not start; log: " + LOG_PATH)

        # Each test class uses distinct client IPs via its own requests; auth limit is per IP,
        # so ordinary tests run with a unique X-Forwarded-For to stay under the limit.
        counter = iter(range(1, 1_000_000))
        original = request

        def with_ip(*args, headers=None, **kwargs):
            h = {"X-Forwarded-For": f"10.0.{next(counter) // 250}.{next(counter) % 250}"}
            h.update(headers or {})
            return original(*args, headers=h, **kwargs)

        globals()["request"] = with_ip
        result = unittest.main(exit=False, verbosity=1).result
    finally:
        server.terminate()
        code = server.wait(timeout=15)
    if code != 0:
        print(f"server exited with code {code}; log: {LOG_PATH}")
        sys.exit(1)
    sys.exit(0 if result.wasSuccessful() else 1)


if __name__ == "__main__":
    main()
