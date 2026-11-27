"""JSON request/response helpers and the API error type."""

import json
from datetime import UTC

from django.http import HttpResponse, JsonResponse


class ApiError(Exception):
    """Raised anywhere in a view; ApiMiddleware turns it into a JSON response."""

    def __init__(self, status, message, *, code=None, headers=None, **extra):
        super().__init__(message)
        self.status = status
        self.body = {"error": message, **({"code": code} if code else {}), **extra}
        self.headers = headers or {}

    @classmethod
    def field(cls, field, message, status=400):
        return cls(status, "Invalid data.", fields={field: [message]})

    @classmethod
    def fields(cls, errors):
        return cls(400, "Invalid data.", fields=errors)

    @classmethod
    def not_found(cls):
        return cls(404, "Not found.")

    @classmethod
    def unauthorized(cls):
        return cls(401, "Invalid or missing access token.", headers={"WWW-Authenticate": "Bearer"})

    def response(self):
        res = JsonResponse(self.body, status=self.status)
        for name, value in self.headers.items():
            res[name] = value
        return res


def ok(body, status=200):
    return JsonResponse(body, status=status, safe=False)


def no_content():
    return HttpResponse(status=204)


def ts(value):
    """Timestamps as the spec renders them: RFC 3339 UTC, second precision."""
    return value.astimezone(UTC).strftime("%Y-%m-%dT%H:%M:%SZ") if value else None


class Body:
    """A strict JSON object body (spec: unknown fields → 400; an empty body is {})."""

    def __init__(self, request, allowed=()):
        raw = request.body
        if not raw:
            self.data = {}
        else:
            content_type = request.META.get("CONTENT_TYPE", "")
            if not content_type.startswith("application/json"):
                raise ApiError(415, "Content-Type must be application/json.")
            try:
                data = json.loads(raw)
            except (ValueError, UnicodeDecodeError):
                raise ApiError(400, "Request body must be valid JSON.") from None
            if not isinstance(data, dict):
                raise ApiError(400, "Request body must be a JSON object.")
            self.data = data
        unknown = [key for key in self.data if key not in allowed]
        if unknown:
            raise ApiError(400, "Unknown fields.", fields=unknown)

    def __contains__(self, key):
        return key in self.data

    def get(self, key):
        return self.data.get(key)

    def str(self, key, required=False):
        """A string field; None when absent or null."""
        value = self.data.get(key)
        if value is None:
            if required:
                raise ApiError.field(key, "This field is required.")
            return None
        if not isinstance(value, str) or not is_valid_text(value):
            raise ApiError.field(key, "Must be a string.")
        return value


def is_valid_text(value):
    """Valid UTF-8 (no lone surrogates from JSON escapes) and no NUL characters."""
    if "\x00" in value:
        return False
    try:
        value.encode("utf-8")
    except UnicodeEncodeError:
        return False
    return True
