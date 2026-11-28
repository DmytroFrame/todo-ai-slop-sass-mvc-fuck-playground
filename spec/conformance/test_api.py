"""
Conformance suite: black-box tests of spec/api/openapi.yaml + spec/README.md.

Run through run.py, which starts the backend and sets:
  TASKLY_BASE_URL  backend URL
  TASKLY_LOG       backend console output (emails)
  TASKLY_DB        DATABASE_URL of the backend
  TASKLY_CMD       backend executable (for `make-admin`)
  TASKLY_PROTOCOL  "1" to include raw-HTTP protocol checks
"""

import copy
import json
import os
import socket
import subprocess
import unittest
import urllib.request
from datetime import datetime, timedelta

from client import (
    PASSWORD,
    REFRESH_PATH,
    TIMESTAMP,
    Client,
    email_token,
    is_sqlite,
    jwt_claims,
    new_email,
    sql,
)

BASE = os.environ.get("TASKLY_BASE_URL", "http://127.0.0.1:8080")
LOG = os.environ.get("TASKLY_LOG", "")
DB = os.environ.get("TASKLY_DB", "")
CMD = os.environ.get("TASKLY_CMD", "")
YEAR = timedelta(days=365)


def client():
    return Client(BASE)


def verified_client(email=None):
    c = client()
    email = email or new_email()
    r = c.signup(email)
    assert r.status == 201, r.body
    token = email_token(LOG, "verify-email", email)
    assert c.post("/api/v1/auth/verify-email", {"token": token}, token=None).status == 200
    c.user["email_verified"] = True
    return c


def parse_ts(value):
    return datetime.strptime(value, "%Y-%m-%dT%H:%M:%SZ")


def age_session(session_id, days):
    """Pretend a session was last used `days` ago."""
    if is_sqlite(DB):
        sql(DB, f"UPDATE sessions SET last_used_at = strftime('%Y-%m-%d %H:%M:%f', 'now', '-{int(days)} days') "
                f"WHERE id = {int(session_id)}")
    else:
        sql(DB, f"UPDATE sessions SET last_used_at = now() - interval '{int(days)} days' WHERE id = {int(session_id)}")


def make_admin(email):
    return subprocess.run([CMD, "make-admin", email], capture_output=True, text=True, env=os.environ)


class AuthTests(unittest.TestCase):
    def test_signup_starts_a_session_with_cookie(self):
        c = client()
        email = "Mixed_" + new_email()
        r = c.signup(email)
        self.assertEqual(r.status, 201, r.body)
        self.assertEqual(set(r.body), {"access_token", "token_type", "expires_in", "session_id", "user"})
        self.assertEqual(r.body["token_type"], "Bearer")
        self.assertEqual(r.body["expires_in"], 900)
        user = r.body["user"]
        self.assertEqual(user["email"], email.lower())
        self.assertFalse(user["email_verified"])
        self.assertFalse(user["is_admin"])
        self.assertEqual(user["plan"], "free")
        self.assertRegex(user["created_at"], TIMESTAMP)

        cookie = r.session_cookie()
        self.assertIsNotNone(cookie)
        self.assertTrue(cookie["value"].startswith("rt_"))
        self.assertEqual(cookie["path"], REFRESH_PATH)
        self.assertEqual(cookie["max-age"], "31536000")
        self.assertIs(cookie["httponly"], True)
        self.assertEqual(cookie["samesite"].lower(), "strict")
        self.assertNotIn("rt_", json.dumps(r.body))  # the refresh token never appears in JSON
        email_token(LOG, "verify-email", email.lower())

    def test_access_token_claims(self):
        c = client()
        r = c.signup()
        claims = jwt_claims(r.body["access_token"])
        self.assertEqual(claims["sub"], str(r.body["user"]["id"]))
        self.assertEqual(claims["sid"], str(r.body["session_id"]))
        self.assertEqual(claims["typ"], "access")
        self.assertEqual(claims["exp"] - claims["iat"], 900)

    def test_signup_validation(self):
        cases = [
            ({"email": "bad", "password": PASSWORD}, "email"),
            ({"email": new_email(), "password": "short"}, "password"),
            ({"email": new_email(), "password": "12345678901"}, "password"),
            ({"email": new_email(), "password": "PassWord"}, "password"),
            ({"email": "alice@example.com", "password": "xxalicexx99"}, "password"),  # contains the local part
            ({"email": new_email()}, "password"),
            ({"email": new_email(), "password": PASSWORD, "full_name": "x" * 151}, "full_name"),
        ]
        for payload, field in cases:
            r = client().post("/api/v1/auth/signup", payload, token=None)
            self.assertEqual(r.status, 400, payload)
            self.assertEqual(r.body["error"], "Invalid data.")
            self.assertIn(field, r.body["fields"], payload)

    def test_duplicate_email(self):
        email = new_email()
        self.assertEqual(client().signup(email).status, 201)
        r = client().signup(email.upper())
        self.assertEqual(r.status, 409)
        self.assertEqual(r.body["fields"]["email"], ["An account with this email already exists."])

    def test_body_format_errors(self):
        c = client()
        r = c.post("/api/v1/auth/login", {"email": "a@b.co", "password": "x", "admin": True}, token=None)
        self.assertEqual((r.status, r.body["error"], r.body["fields"]), (400, "Unknown fields.", ["admin"]))
        r = c.post("/api/v1/auth/login", raw=b"{nope", content_type="application/json", token=None)
        self.assertEqual(r.status, 400)
        r = c.post("/api/v1/auth/login", raw=b"[]", content_type="application/json", token=None)
        self.assertEqual(r.status, 400)
        r = c.post("/api/v1/auth/login", raw=b"{}", content_type="text/plain", token=None)
        self.assertEqual(r.status, 415)

    def test_login(self):
        a = verified_client()
        email = a.user["email"]
        b = client()
        r = b.login(email.upper())
        self.assertEqual(r.status, 200, r.body)
        self.assertIsNotNone(r.session_cookie())
        self.assertNotEqual(b.session_id, a.session_id)  # every login is a new session
        self.assertEqual(b.get("/api/v1/me").body["email"], email)

        for creds in ({"email": email, "password": "wrong-pass"}, {"email": new_email(), "password": PASSWORD}):
            r = client().post("/api/v1/auth/login", creds, token=None)
            self.assertEqual((r.status, r.body["error"]), (401, "Invalid email or password."))
            self.assertIsNone(r.session_cookie())

    def test_unverified_user_cannot_use_todos(self):
        c = client()
        c.signup()
        r = c.get("/api/v1/todos")
        self.assertEqual((r.status, r.body["code"]), (403, "email_not_verified"))

    def test_verification_is_single_use(self):
        c = client()
        email = new_email()
        c.signup(email)
        token = email_token(LOG, "verify-email", email)
        r = c.post("/api/v1/auth/verify-email", {"token": token}, token=None)
        self.assertEqual(r.status, 200)
        self.assertTrue(r.body["user"]["email_verified"])
        r = c.post("/api/v1/auth/verify-email", {"token": token}, token=None)
        self.assertEqual((r.status, r.body["code"]), (400, "invalid_token"))

    def test_resend_verification(self):
        c = client()
        c.signup()
        r = c.post("/api/v1/auth/resend-verification")
        self.assertEqual(r.status, 429)  # the signup email was sent < 60 s ago
        self.assertGreater(int(r.headers["Retry-After"]), 0)
        v = verified_client()
        r = v.post("/api/v1/auth/resend-verification")
        self.assertEqual((r.status, r.body["code"]), (400, "already_verified"))

    def test_password_reset_ends_all_sessions(self):
        a = client()
        email = new_email()
        a.signup(email)
        b = client()
        b.login(email)

        r = client().post("/api/v1/auth/password-reset", {"email": email}, token=None)
        self.assertEqual(r.status, 202)
        token = email_token(LOG, "reset-password", email)
        r = client().post("/api/v1/auth/password-reset/confirm", {"token": token, "new_password": "short"}, token=None)
        self.assertEqual(r.status, 400)  # rejected inside the transaction: the link still works
        r = a.post("/api/v1/auth/password-reset/confirm",
                   {"token": token, "new_password": "An0ther-strong-pass"}, token=None)
        self.assertEqual(r.status, 204)
        self.assertEqual(r.session_cookie()["max-age"], "0")

        for c in (a, b):
            self.assertEqual(c.get("/api/v1/me").status, 401)
        self.assertEqual(b.refresh().status, 401)
        c = client()
        r = c.login(email, "An0ther-strong-pass")
        self.assertEqual(r.status, 200)
        self.assertTrue(r.body["user"]["email_verified"])
        r = client().post("/api/v1/auth/password-reset/confirm",
                          {"token": token, "new_password": "Yet-another-pass1"}, token=None)
        self.assertEqual(r.status, 400)

    def test_password_reset_does_not_reveal_accounts(self):
        r = client().post("/api/v1/auth/password-reset", {"email": new_email()}, token=None)
        self.assertEqual(r.status, 202)

    def test_bad_access_tokens(self):
        c = verified_client()
        head, payload, sig = c.access_token.split(".")
        forged = f"{head}.{payload}.{sig[:-2]}{'AA' if sig[-2:] != 'AA' else 'BB'}"
        for bad in (forged, "garbage", "a.b.c", f"eyJhbGciOiJub25lIn0.{payload}."):
            r = c.get("/api/v1/me", token=bad)
            self.assertEqual(r.status, 401, bad)
            self.assertEqual(r.headers["WWW-Authenticate"], "Bearer")
        self.assertEqual(c.get("/api/v1/me", token=None).status, 401)


class RefreshTests(unittest.TestCase):
    def test_refresh_rotates_the_cookie(self):
        c = verified_client()
        old_cookie, old_session = c.cookie().value, c.session_id
        r = c.refresh()
        self.assertEqual(r.status, 200, r.body)
        self.assertEqual(set(r.body), {"access_token", "token_type", "expires_in", "session_id"})
        self.assertEqual(r.body["session_id"], old_session)
        self.assertNotEqual(r.session_cookie()["value"], old_cookie)
        self.assertEqual(r.session_cookie()["path"], REFRESH_PATH)
        self.assertEqual(c.get("/api/v1/me").status, 200)

    def test_cookie_is_scoped_to_the_refresh_endpoint(self):
        c = client()
        c.signup()
        self.assertEqual(c.cookie().path, REFRESH_PATH)

        def sends_cookie(path):
            req = urllib.request.Request(BASE + path)
            c.jar.add_cookie_header(req)
            return req.has_header("Cookie")

        self.assertTrue(sends_cookie(REFRESH_PATH))
        for path in ("/api/v1/me", "/api/v1/auth/login", "/api/v1/sessions"):
            self.assertFalse(sends_cookie(path), path)

    def test_refresh_requires_csrf_header(self):
        c = verified_client()
        before = c.cookie().value
        r = c.refresh(csrf=False)
        self.assertEqual((r.status, r.body["code"]), (403, "csrf_check_failed"))
        self.assertEqual(c.cookie().value, before)  # nothing rotated
        self.assertEqual(c.refresh().status, 200)

    def test_refresh_without_cookie(self):
        r = client().refresh()
        self.assertEqual(r.status, 401)

    def test_refresh_token_is_never_accepted_in_the_body(self):
        c = client()
        r = c.signup()
        stolen = r.session_cookie()["value"]
        other = client()
        r = other.post(REFRESH_PATH, {"refresh_token": stolen}, headers={"X-Requested-With": "x"}, token=None)
        self.assertIn(r.status, (400, 401))
        self.assertNotIn("access_token", r.body or {})

    def test_replayed_refresh_token_ends_only_that_session(self):
        a = verified_client()
        email = a.user["email"]
        b = client()
        b.login(email)

        stolen = a.cookie().value
        self.assertEqual(a.refresh().status, 200)  # rotation: `stolen` is now the previous token
        thief = client()
        copied = copy.copy(a.cookie())
        copied.value = stolen
        thief.jar.set_cookie(copied)
        r = thief.refresh()
        self.assertEqual(r.status, 401)
        self.assertEqual(r.session_cookie()["max-age"], "0")

        self.assertEqual(a.get("/api/v1/me").status, 401)   # that session is gone…
        self.assertEqual(a.refresh().status, 401)
        self.assertEqual(b.get("/api/v1/me").status, 200)   # …the others are not
        self.assertEqual(b.refresh().status, 200)

    def test_refresh_updates_activity(self):
        c = verified_client()
        age_session(c.session_id, 30)
        before = c.get("/api/v1/sessions").body["results"][0]["last_used_at"]
        self.assertEqual(c.refresh().status, 200)
        after = c.get("/api/v1/sessions").body["results"][0]
        self.assertGreater(parse_ts(after["last_used_at"]), parse_ts(before))
        self.assertEqual(parse_ts(after["expires_at"]) - parse_ts(after["last_used_at"]), YEAR)


class SessionTests(unittest.TestCase):
    def setUp(self):
        self.a = verified_client()
        self.email = self.a.user["email"]
        self.b = client()
        self.b.login(self.email)

    def test_list_sessions(self):
        r = self.a.get("/api/v1/sessions")
        self.assertEqual(r.status, 200)
        sessions = r.body["results"]
        self.assertEqual(len(sessions), 2)
        self.assertEqual({s["id"] for s in sessions}, {self.a.session_id, self.b.session_id})
        current = [s for s in sessions if s["current"]]
        self.assertEqual([s["id"] for s in current], [self.a.session_id])
        for s in sessions:
            self.assertEqual(set(s), {"id", "current", "created_at", "last_used_at", "expires_at", "user_agent", "ip"})
            for key in ("created_at", "last_used_at", "expires_at"):
                self.assertRegex(s[key], TIMESTAMP)
            self.assertEqual(parse_ts(s["expires_at"]) - parse_ts(s["last_used_at"]), YEAR)
        self.assertEqual({s["ip"] for s in sessions}, {self.a.ip, self.b.ip})
        self.assertEqual(self.a.get("/api/v1/me").body["usage"]["sessions"], 2)

    def test_delete_another_device(self):
        r = self.a.delete(f"/api/v1/sessions/{self.b.session_id}")
        self.assertEqual(r.status, 204)
        self.assertEqual(self.b.get("/api/v1/me").status, 401)  # access token dies with the session
        self.assertEqual(self.b.refresh().status, 401)
        self.assertEqual(self.a.get("/api/v1/me").status, 200)
        self.assertEqual(self.a.delete(f"/api/v1/sessions/{self.b.session_id}").status, 404)

    def test_cannot_touch_other_users_sessions(self):
        stranger = verified_client()
        self.assertEqual(stranger.delete(f"/api/v1/sessions/{self.a.session_id}").status, 404)
        self.assertNotIn(self.a.session_id, [s["id"] for s in stranger.get("/api/v1/sessions").body["results"]])

    def test_logout(self):
        r = self.a.delete("/api/v1/sessions/current")
        self.assertEqual(r.status, 204)
        self.assertEqual(r.session_cookie()["max-age"], "0")
        self.assertIsNone(self.a.cookie())
        self.assertEqual(self.a.get("/api/v1/me").status, 401)
        self.assertEqual(self.b.get("/api/v1/me").status, 200)

    def test_sign_out_everywhere_else(self):
        third = client()
        third.login(self.email)
        r = self.a.delete("/api/v1/sessions?keep_current=true")
        self.assertEqual((r.status, r.body), (200, {"deleted": 2}))
        self.assertIsNone(r.session_cookie())
        self.assertEqual(self.a.get("/api/v1/me").status, 200)
        for c in (self.b, third):
            self.assertEqual(c.get("/api/v1/me").status, 401)

    def test_sign_out_everywhere(self):
        r = self.a.delete("/api/v1/sessions")
        self.assertEqual((r.status, r.body), (200, {"deleted": 2}))
        self.assertEqual(r.session_cookie()["max-age"], "0")
        for c in (self.a, self.b):
            self.assertEqual(c.get("/api/v1/me").status, 401)

    def test_password_change_keeps_sessions_unless_asked(self):
        r = self.a.post("/api/v1/me/password", {"current_password": PASSWORD, "new_password": "New-pass-12345"})
        self.assertEqual((r.status, r.body), (200, {"signed_out_sessions": 0}))
        self.assertEqual(self.b.get("/api/v1/me").status, 200)

        r = self.a.post("/api/v1/me/password", {"current_password": "New-pass-12345",
                                                "new_password": "Third-pass-12345",
                                                "sign_out_other_sessions": True})
        self.assertEqual((r.status, r.body), (200, {"signed_out_sessions": 1}))
        self.assertEqual(self.a.get("/api/v1/me").status, 200)
        self.assertEqual(self.a.refresh().status, 200)
        self.assertEqual(self.b.get("/api/v1/me").status, 401)

        r = self.a.post("/api/v1/me/password", {"current_password": "nope", "new_password": "Whatever-12345"})
        self.assertEqual(r.status, 400)
        self.assertIn("current_password", r.body["fields"])

    def test_sessions_expire_after_a_year_of_inactivity(self):
        age_session(self.b.session_id, 364)
        self.assertEqual(self.b.refresh().status, 200)  # still valid; refreshing renews it
        age_session(self.b.session_id, 366)
        self.assertEqual(self.b.refresh().status, 401)
        self.assertEqual(self.b.get("/api/v1/me").status, 401)
        ids = [s["id"] for s in self.a.get("/api/v1/sessions").body["results"]]
        self.assertEqual(ids, [self.a.session_id])


class AccountTests(unittest.TestCase):
    def setUp(self):
        self.c = verified_client()

    def test_me(self):
        r = self.c.get("/api/v1/me")
        self.assertEqual(r.status, 200)
        self.assertEqual(r.body["subscription"]["code"], "free")
        self.assertEqual(r.body["usage"], {"todos": 0, "api_tokens": 0, "sessions": 1})

    def test_update_profile(self):
        r = self.c.patch("/api/v1/me", {"full_name": "Олена Ковальчук"})
        self.assertEqual((r.status, r.body["full_name"]), (200, "Олена Ковальчук"))
        self.assertEqual(self.c.patch("/api/v1/me", {"full_name": "x" * 151}).status, 400)
        self.assertEqual(self.c.patch("/api/v1/me", {"email": "x@y.z"}).status, 400)

    def test_plans(self):
        r = client().get("/api/v1/plans", token=None)
        self.assertEqual([p["code"] for p in r.body["plans"]], ["free", "pro"])
        self.assertEqual(r.body["plans"][0]["max_todos"], 50)
        self.assertIsNone(r.body["plans"][1]["max_todos"])
        self.assertEqual(self.c.put("/api/v1/me/plan", {"plan": "enterprise"}).status, 400)
        r = self.c.put("/api/v1/me/plan", {"plan": "pro"})
        self.assertEqual((r.status, r.body["subscription"]["code"]), (200, "pro"))

    def test_api_tokens(self):
        r = self.c.post("/api/v1/me/tokens", {"name": "CLI"})
        self.assertEqual(r.status, 201, r.body)
        key = r.body["key"]
        self.assertTrue(key.startswith("tk_"))
        self.assertEqual(r.body["prefix"], key[:10])
        self.assertIsNone(r.body["last_used_at"])

        r2 = self.c.post("/api/v1/me/tokens", {"name": "second"})
        self.assertEqual((r2.status, r2.body["code"]), (403, "plan_limit_reached"))
        self.assertEqual(self.c.post("/api/v1/me/tokens", {"name": "   "}).status, 400)

        self.assertEqual(self.c.get("/api/v1/todos", token=key).status, 200)
        for path in ("/api/v1/me", "/api/v1/sessions", "/api/v1/admin/users"):
            self.assertEqual(self.c.get(path, token=key).status, 401, path)

        listed = self.c.get("/api/v1/me/tokens").body["results"]
        self.assertEqual(len(listed), 1)
        self.assertNotIn("key", listed[0])
        self.assertRegex(listed[0]["last_used_at"], TIMESTAMP)

        self.assertEqual(self.c.delete(f"/api/v1/me/tokens/{r.body['id']}").status, 204)
        self.assertEqual(self.c.get("/api/v1/todos", token=key).status, 401)

    def test_cannot_delete_other_users_token(self):
        other = verified_client()
        created = other.post("/api/v1/me/tokens", {"name": "theirs"}).body
        self.assertEqual(self.c.delete(f"/api/v1/me/tokens/{created['id']}").status, 404)

    def test_delete_account(self):
        email = self.c.user["email"]
        self.assertEqual(self.c.delete("/api/v1/me", {"password": "wrong"}).status, 400)
        r = self.c.delete("/api/v1/me", {"password": PASSWORD})
        self.assertEqual(r.status, 204)
        self.assertEqual(r.session_cookie()["max-age"], "0")
        self.assertEqual(self.c.get("/api/v1/me").status, 401)
        self.assertEqual(client().login(email).status, 401)


class TodoTests(unittest.TestCase):
    def setUp(self):
        self.c = verified_client()

    def create(self, **fields):
        r = self.c.post("/api/v1/todos", fields)
        self.assertEqual(r.status, 201, r.body)
        return r.body

    def test_crud(self):
        todo = self.create(title="Write API", priority="high", due_date="2030-01-01", notes="in C")
        self.assertEqual((todo["priority"], todo["due_date"], todo["is_done"]), ("high", "2030-01-01", False))
        self.assertIsNone(todo["completed_at"])
        for key in ("created_at", "updated_at"):
            self.assertRegex(todo[key], TIMESTAMP)

        url = f"/api/v1/todos/{todo['id']}"
        r = self.c.patch(url, {"is_done": True})
        self.assertEqual(r.status, 200)
        self.assertRegex(r.body["completed_at"], TIMESTAMP)
        self.assertEqual((r.body["title"], r.body["priority"], r.body["notes"]), ("Write API", "high", "in C"))

        r = self.c.patch(url, {"is_done": False, "due_date": None, "notes": None})
        self.assertEqual((r.body["completed_at"], r.body["due_date"], r.body["notes"]), (None, None, ""))

        self.assertEqual(self.c.get(url).body["id"], todo["id"])
        self.assertEqual(self.c.delete(url).status, 204)
        self.assertEqual(self.c.get(url).status, 404)
        self.assertEqual(self.c.get("/api/v1/todos/abc").status, 404)

    def test_validation(self):
        bad = [
            {"title": ""},
            {"title": "   "},
            {"title": "x" * 201},
            {"title": "x", "priority": "urgent"},
            {"title": "x", "due_date": "2023-02-30"},
            {"title": "x", "due_date": "2024-1-01"},
            {"title": "x", "is_done": "yes"},
            {"title": 5},
            {"title": "x", "owner_id": 1},
        ]
        for payload in bad:
            self.assertEqual(self.c.post("/api/v1/todos", payload).status, 400, payload)
        r = self.c.post("/api/v1/todos", {"title": "", "priority": "x"})
        self.assertEqual(set(r.body["fields"]), {"title", "priority"})

    def test_unicode(self):
        todo = self.create(title="Купити молоко 🥛 " + "ї" * 180)
        self.assertTrue(todo["title"].startswith("Купити"))

    def test_filters_search_order_and_paging(self):
        self.create(title="Open task", priority="low")
        self.create(title="Closed task", is_done=True)
        self.create(title="Late task", due_date="2000-01-01")
        self.create(title="100% sure_thing", priority="high")

        def titles(query):
            r = self.c.get("/api/v1/todos" + query)
            self.assertEqual(r.status, 200, r.body)
            return [t["title"] for t in r.body["results"]]

        self.assertEqual(titles("?status=all"), ["100% sure_thing", "Late task", "Open task", "Closed task"])
        self.assertEqual(titles("?status=done"), ["Closed task"])
        self.assertEqual(titles("?status=overdue"), ["Late task"])
        self.assertEqual(titles("?status=active&q=TASK"), ["Late task", "Open task"])
        self.assertEqual(titles("?q=%25"), ["100% sure_thing"])  # LIKE wildcards are literal
        self.assertEqual(titles("?q=_"), ["100% sure_thing"])
        r = self.c.get("/api/v1/todos?status=nope")
        self.assertEqual(r.status, 400)
        self.assertEqual(r.body["allowed"], ["all", "active", "done", "overdue"])
        self.assertEqual(self.c.get("/api/v1/todos?limit=abc").status, 400)
        r = self.c.get("/api/v1/todos?limit=2&offset=3")
        self.assertEqual((r.body["count"], r.body["limit"], r.body["offset"], len(r.body["results"])), (4, 2, 3, 1))
        self.assertEqual(self.c.get("/api/v1/todos?limit=1000").body["limit"], 100)

    def test_clear_completed(self):
        self.create(title="a", is_done=True)
        self.create(title="b")
        self.assertEqual(self.c.post("/api/v1/todos/clear-completed").body, {"deleted": 1})

    def test_isolation(self):
        todo = self.create(title="Private")
        other = verified_client()
        url = f"/api/v1/todos/{todo['id']}"
        self.assertEqual(other.get(url).status, 404)
        self.assertEqual(other.patch(url, {"title": "hijack"}).status, 404)
        self.assertEqual(other.delete(url).status, 404)
        self.assertEqual(other.get("/api/v1/todos").body["count"], 0)

    def test_plan_limit(self):
        for i in range(50):
            self.create(title=f"t{i}")
        r = self.c.post("/api/v1/todos", {"title": "over"})
        self.assertEqual((r.status, r.body["code"]), (403, "plan_limit_reached"))
        self.c.put("/api/v1/me/plan", {"plan": "pro"})
        self.create(title="now allowed")


class AdminTests(unittest.TestCase):
    def setUp(self):
        self.admin = verified_client()
        result = make_admin(self.admin.user["email"])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.user = verified_client()
        self.user_laptop = client()
        self.user_laptop.login(self.user.user["email"])

    def test_admin_flag_is_visible(self):
        self.assertTrue(self.admin.get("/api/v1/me").body["is_admin"])
        self.assertFalse(self.user.get("/api/v1/me").body["is_admin"])

    def test_make_admin_unknown_user(self):
        self.assertEqual(make_admin(new_email()).returncode, 1)

    def test_non_admins_are_rejected(self):
        for method, path in (("GET", "/api/v1/admin/users"), ("GET", "/api/v1/admin/sessions"),
                             ("DELETE", f"/api/v1/admin/sessions/{self.admin.session_id}"),
                             ("DELETE", f"/api/v1/admin/users/{self.admin.user['id']}/sessions")):
            r = self.user.request(method, path)
            self.assertEqual((r.status, r.body["code"]), (403, "admin_required"), path)
        self.assertEqual(self.admin.get("/api/v1/admin/users", token=None).status, 401)

    def test_list_users(self):
        r = self.admin.get(f"/api/v1/admin/users?q={self.user.user['email']}")
        self.assertEqual(r.status, 200, r.body)
        self.assertEqual(r.body["count"], 1)
        row = r.body["results"][0]
        self.assertEqual(row["email"], self.user.user["email"])
        self.assertEqual(row["session_count"], 2)
        self.assertTrue(row["is_active"])
        self.assertRegex(row["last_login_at"], TIMESTAMP)
        self.assertGreaterEqual(self.admin.get("/api/v1/admin/users?limit=1").body["count"], 2)

    def test_list_and_end_any_session(self):
        uid = self.user.user["id"]
        r = self.admin.get(f"/api/v1/admin/sessions?user_id={uid}")
        self.assertEqual(r.status, 200, r.body)
        self.assertEqual(r.body["count"], 2)
        self.assertEqual({s["id"] for s in r.body["results"]}, {self.user.session_id, self.user_laptop.session_id})
        for s in r.body["results"]:
            self.assertEqual(s["user"], {"id": uid, "email": self.user.user["email"]})
            self.assertNotIn("current", s)
        everyone = self.admin.get("/api/v1/admin/sessions?limit=100").body
        self.assertGreaterEqual(everyone["count"], 3)
        self.assertEqual(self.admin.get("/api/v1/admin/sessions?user_id=x").status, 400)

        self.assertEqual(self.admin.delete(f"/api/v1/admin/sessions/{self.user_laptop.session_id}").status, 204)
        self.assertEqual(self.user_laptop.get("/api/v1/me").status, 401)
        self.assertEqual(self.user.get("/api/v1/me").status, 200)
        self.assertEqual(self.admin.delete(f"/api/v1/admin/sessions/{self.user_laptop.session_id}").status, 404)

        r = self.admin.delete(f"/api/v1/admin/users/{uid}/sessions")
        self.assertEqual((r.status, r.body), (200, {"deleted": 1}))
        self.assertEqual(self.user.get("/api/v1/me").status, 401)
        self.assertEqual(self.admin.delete("/api/v1/admin/users/999999999/sessions").status, 404)


class HttpTests(unittest.TestCase):
    def test_not_found_and_method_not_allowed(self):
        c = client()
        r = c.get("/nope")
        self.assertEqual((r.status, r.body["error"]), (404, "Not found."))
        r = c.put("/api/v1/todos")
        self.assertEqual(r.status, 405)
        self.assertIn("GET", r.headers["Allow"])
        self.assertIn("error", r.body)

    def test_health_trailing_slash_and_headers(self):
        r = client().get("/healthz", token=None)
        self.assertEqual(r.body, {"status": "ok", "database": "ok"})
        self.assertEqual(r.headers["X-Content-Type-Options"], "nosniff")
        self.assertEqual(r.headers["Cache-Control"], "no-store")
        self.assertEqual(client().get("/api/v1/plans/", token=None).status, 200)

    def test_body_too_large(self):
        r = client().post("/api/v1/auth/login", raw=b"{" + b" " * (1024 * 1024 + 10) + b"}",
                          content_type="application/json", token=None)
        self.assertEqual(r.status, 413)


@unittest.skipUnless(os.environ.get("TASKLY_PROTOCOL") == "1", "backend sits behind an app server")
class ProtocolTests(unittest.TestCase):
    """Raw HTTP/1.1 checks for backends that serve HTTP directly (spec/README.md §6)."""

    def raw(self, data):
        host, port = BASE.removeprefix("http://").split(":")
        with socket.create_connection((host, int(port)), timeout=5) as s:
            s.sendall(data)
            chunks = []
            while chunk := s.recv(65536):
                chunks.append(chunk)
        return b"".join(chunks).decode(errors="replace")

    # Every HTTP/1.1 request carries Host (RFC 9112 §3.2); servers may reject one without it.
    def test_malformed_requests(self):
        self.assertIn(" 400 ", self.raw(b"GARBAGE\r\n\r\n").split("\r\n")[0])
        self.assertIn(" 501 ", self.raw(b"POST /api/v1/auth/login HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n"))
        self.assertIn(" 413 ", self.raw(b"POST /api/v1/auth/login HTTP/1.1\r\nHost: x\r\nContent-Length: 99999999\r\n\r\n"))
        self.assertIn(" 431 ", self.raw(b"GET / HTTP/1.1\r\nHost: x\r\nX: " + b"a" * 20000 + b"\r\n\r\n"))

    def test_keep_alive_pipelining(self):
        resp = self.raw(b"GET /healthz HTTP/1.1\r\nHost: x\r\n\r\n"
                        b"GET /api/v1/plans HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
        self.assertEqual(resp.count("HTTP/1.1 200 OK"), 2)

    def test_head_has_no_body(self):
        resp = self.raw(b"HEAD /healthz HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
        self.assertTrue(resp.startswith("HTTP/1.1 200"))
        self.assertTrue(resp.endswith("\r\n\r\n"))


class ZRateLimitTests(unittest.TestCase):
    """Named to run last; uses its own client IP."""

    def test_auth_rate_limit(self):
        c = client()
        statuses = [c.post("/api/v1/auth/login", {"email": "x@example.com", "password": "y"}, token=None).status
                    for _ in range(35)]
        self.assertEqual(statuses[0], 401)
        self.assertIn(429, statuses)


if __name__ == "__main__":
    unittest.main()
