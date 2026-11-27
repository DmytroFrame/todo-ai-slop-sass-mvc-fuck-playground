"""Plans, rate limiting and email delivery."""

import smtplib
import sys
import threading
import time
from email.message import EmailMessage
from urllib.parse import urlsplit

from django.conf import settings

PLANS = [
    {
        "code": "free",
        "name": "Free",
        "price_monthly": 0,
        "max_todos": 50,
        "max_api_tokens": 1,
        "features": ["Up to 50 tasks", "1 API token", "Priorities & due dates"],
    },
    {
        "code": "pro",
        "name": "Pro",
        "price_monthly": 9,
        "max_todos": None,
        "max_api_tokens": 10,
        "features": ["Unlimited tasks", "10 API tokens", "Priorities & due dates", "Priority support"],
    },
]
PLANS_BY_CODE = {p["code"]: p for p in PLANS}


def plan(code):
    return PLANS_BY_CODE.get(code, PLANS[0])


class RateLimiter:
    """Fixed one-minute windows per key. Per process: run `serve` with one process,
    or move this to a shared store when scaling out."""

    WINDOW = 60
    MAX_KEYS = 100_000

    def __init__(self):
        self._lock = threading.Lock()
        self._windows = {}

    def check(self, key, limit, now=None):
        """None if allowed, else seconds until the window resets."""
        if limit <= 0:
            return None
        now = int(now if now is not None else time.time())
        window = now - now % self.WINDOW
        with self._lock:
            if len(self._windows) >= self.MAX_KEYS:
                self._windows = {k: v for k, v in self._windows.items() if v[0] == window}
            start, count = self._windows.get(key, (window, 0))
            if start != window:
                start, count = window, 0
            if count >= limit:
                return window + self.WINDOW - now
            self._windows[key] = (start, count + 1)
            return None


rate_limiter = RateLimiter()


def send_mail(to, subject, body):
    """Console: print in the format the conformance suite reads. SMTP: send in the background."""
    cfg = settings.TASKLY
    if cfg["EMAIL_BACKEND"] == "console":
        sys.stderr.write(
            f"----- email -----\nTo: <{to}>\nFrom: {cfg['SITE_NAME']} <{cfg['EMAIL_FROM']}>\n"
            f"Subject: {subject}\n\n{body}\n-----------------\n"
        )
        sys.stderr.flush()
        return
    message = EmailMessage()
    message["From"] = f"{cfg['SITE_NAME']} <{cfg['EMAIL_FROM']}>"
    message["To"] = to
    message["Subject"] = subject
    message.set_content(body)
    threading.Thread(target=_smtp_send, args=(message,), daemon=True).start()


def _smtp_send(message):
    cfg = settings.TASKLY
    url = urlsplit(cfg["SMTP_URL"])
    try:
        smtp_class = smtplib.SMTP_SSL if url.scheme == "smtps" else smtplib.SMTP
        with smtp_class(url.hostname, url.port or (465 if url.scheme == "smtps" else 587), timeout=30) as smtp:
            if url.scheme == "smtp" and cfg["SMTP_TLS"]:
                smtp.starttls()
            if cfg["SMTP_USER"]:
                smtp.login(cfg["SMTP_USER"], cfg["SMTP_PASSWORD"] or "")
            smtp.send_message(message)
    except (OSError, smtplib.SMTPException) as exc:
        sys.stderr.write(f"mailer: sending to {message['To']} failed: {exc}\n")
