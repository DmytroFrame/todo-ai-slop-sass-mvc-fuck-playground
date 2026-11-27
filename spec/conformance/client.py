"""
Test client for conformance suites: one instance = one browser-like client with its
own cookie jar (cookies respect Path, like a browser) and its own client IP (sent as
X-Forwarded-For; backends run with TRUST_PROXY=1 so rate limits don't collide).
Standard library only.
"""

import base64
import itertools
import json
import os
import re
import sqlite3
import subprocess
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from http.cookiejar import CookieJar
from urllib.parse import urlsplit

PASSWORD = "Sup3r-secret-pass"
REFRESH_PATH = "/api/v1/auth/refresh"
COOKIE = "taskly_refresh"
TIMESTAMP = re.compile(r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$")

_ip_counter = itertools.count(1)
_email_counter = itertools.count(1)


def new_email(prefix="user"):
    return f"{prefix}{next(_email_counter)}_{os.getpid()}_{int(time.time() * 1000) % 100000}@example.com"


@dataclass
class Response:
    status: int
    body: object
    headers: object

    def set_cookies(self):
        return self.headers.get_all("Set-Cookie") or []

    def session_cookie(self):
        """The Set-Cookie for the refresh token, parsed into {attribute: value}."""
        for raw in self.set_cookies():
            if raw.startswith(f"{COOKIE}="):
                parts = [p.strip() for p in raw.split(";")]
                attrs = {"value": parts[0].split("=", 1)[1]}
                for p in parts[1:]:
                    k, _, v = p.partition("=")
                    attrs[k.lower()] = v or True
                return attrs
        return None


class Client:
    def __init__(self, base_url):
        self.base_url = base_url.rstrip("/")
        self.jar = CookieJar()
        self.opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(self.jar))
        n = next(_ip_counter)
        self.ip = f"10.{n // 65536 % 256}.{n // 256 % 256}.{n % 256}"
        self.access_token = None
        self.session_id = None
        self.user = None

    # ------------------------------------------------------------------ HTTP
    def request(self, method, path, body=None, *, token="session", headers=None, raw=None, content_type=None):
        """token: "session" = this client's access token, None = none, or an explicit token."""
        hdrs = {"Accept": "application/json", "X-Forwarded-For": self.ip}
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            hdrs["Content-Type"] = "application/json"
        if raw is not None:
            data = raw
        if content_type:
            hdrs["Content-Type"] = content_type
        bearer = self.access_token if token == "session" else token
        if bearer:
            hdrs["Authorization"] = f"Bearer {bearer}"
        hdrs.update(headers or {})
        req = urllib.request.Request(self.base_url + path, data=data, method=method, headers=hdrs)
        try:
            resp = self.opener.open(req, timeout=15)
        except urllib.error.HTTPError as e:
            resp = e
        with resp:
            raw_body = resp.read()
            status, resp_headers = resp.status, resp.headers
        payload = json.loads(raw_body) if raw_body else None
        return Response(status, payload, resp_headers)

    def get(self, path, **kw):
        return self.request("GET", path, **kw)

    def post(self, path, body=None, **kw):
        return self.request("POST", path, body, **kw)

    def patch(self, path, body=None, **kw):
        return self.request("PATCH", path, body, **kw)

    def put(self, path, body=None, **kw):
        return self.request("PUT", path, body, **kw)

    def delete(self, path, body=None, **kw):
        return self.request("DELETE", path, body, **kw)

    # --------------------------------------------------------------- session
    def cookie(self):
        """The refresh cookie as stored in the jar (or None)."""
        for c in self.jar:
            if c.name == COOKIE:
                return c
        return None

    def _remember(self, response):
        if response.status in (200, 201) and isinstance(response.body, dict) and "access_token" in response.body:
            self.access_token = response.body["access_token"]
            self.session_id = response.body["session_id"]
            self.user = response.body.get("user", self.user)
        return response

    def signup(self, email=None, password=PASSWORD, **extra):
        email = email or new_email()
        return self._remember(self.post("/api/v1/auth/signup", {"email": email, "password": password, **extra}))

    def login(self, email, password=PASSWORD):
        return self._remember(self.post("/api/v1/auth/login", {"email": email, "password": password}))

    def refresh(self, csrf=True):
        headers = {"X-Requested-With": "conformance"} if csrf else {}
        return self._remember(self.post(REFRESH_PATH, headers=headers, token=None))


# ------------------------------------------------------------------- helpers
def jwt_claims(token):
    payload = token.split(".")[1]
    return json.loads(base64.urlsafe_b64decode(payload + "=" * (-len(payload) % 4)))


def email_token(log_path, kind, email, timeout=5.0):
    """Newest `/<kind>?token=…` link sent to `email`, read from the backend's console output."""
    pattern = re.compile(rf"To: <{re.escape(email)}>.*?/{kind}\?token=([A-Za-z0-9_-]+)", re.S)
    deadline = time.time() + timeout
    while True:
        with open(log_path, encoding="utf-8", errors="replace") as f:
            found = pattern.findall(f.read())
        if found:
            return found[-1]
        if time.time() > deadline:
            raise AssertionError(f"no {kind} email for {email} in {log_path}")
        time.sleep(0.05)


def sql(db_url, statement, params=()):
    """Run one statement against the backend's database (PostgreSQL via psql, or SQLite)."""
    if db_url.startswith("sqlite:///"):
        db = sqlite3.connect(sqlite_path(db_url), timeout=10)
        try:
            with db:  # commits
                return db.execute(statement, params).fetchall()
        finally:
            db.close()
    if params:
        raise ValueError("params are only supported for SQLite; inline trusted values instead")
    out = subprocess.run(
        ["psql", db_url, "-X", "-q", "-A", "-t", "-v", "ON_ERROR_STOP=1", "-c", statement],
        check=True, capture_output=True, text=True,
    ).stdout
    return [tuple(line.split("|")) for line in out.splitlines() if line]


def is_sqlite(db_url):
    return db_url.startswith("sqlite:///")


def sqlite_path(db_url):
    return urlsplit(db_url).path
