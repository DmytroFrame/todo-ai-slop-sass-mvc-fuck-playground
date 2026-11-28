"""Authentication and sessions (spec/README.md §1)."""

import functools
from datetime import timedelta

from django.conf import settings
from django.utils import timezone

from . import replicas
from .http import ApiError
from .models import ApiToken, Session, User
from .security import random_token, sha256_hex, sign_access_token, verify_access_token

COOKIE_NAME = "taskly_refresh"
COOKIE_PATH = "/api/v1/auth/refresh"
SESSION_IDLE = timedelta(days=365)


def client_ip(request):
    if settings.TASKLY["TRUST_PROXY"]:
        first = request.META.get("HTTP_X_FORWARDED_FOR", "").split(",")[0].strip()
        if first and len(first) < 64:
            return first
    return request.META.get("REMOTE_ADDR", "")


def user_agent(request):
    return request.META.get("HTTP_USER_AGENT", "")[:255]


def alive_since():
    """Sessions last used after this moment are alive."""
    return timezone.now() - SESSION_IDLE


# --------------------------------------------------------------- cookies


def set_refresh_cookie(response, token):
    """Set the refresh cookie, or expire it when token is None."""
    response.set_cookie(
        COOKIE_NAME,
        token or "",
        max_age=365 * 24 * 3600 if token else 0,
        path=COOKIE_PATH,
        secure=settings.TASKLY["COOKIE_SECURE"],
        httponly=True,
        samesite="Strict",
    )
    return response


def access_token_json(user_id, session_id):
    return {
        "access_token": sign_access_token(user_id, session_id),
        "token_type": "Bearer",
        "expires_in": settings.TASKLY["ACCESS_TOKEN_TTL"],
        "session_id": session_id,
    }


def start_session(request, user):
    """Create a session (login/signup). Returns (response body without user, refresh token)."""
    Session.objects.filter(user=user, last_used_at__lte=alive_since()).delete()
    refresh = random_token("rt_")
    session = Session.objects.create(
        user=user,
        refresh_token_hash=sha256_hex(refresh),
        user_agent=user_agent(request),
        ip=client_ip(request),
    )
    return access_token_json(user.id, session.id), refresh


# -------------------------------------------------------- authentication


def _bearer(request):
    scheme, _, token = request.META.get("HTTP_AUTHORIZATION", "").partition(" ")
    token = token.strip()
    return token if scheme.lower() == "bearer" and token else None


def _from_jwt(token):
    """A valid JWT is not enough: its session must still exist."""
    ids = verify_access_token(token)
    if not ids:
        return None
    user_id, session_id = ids
    alive = Session.objects.filter(id=session_id, user_id=user_id, last_used_at__gt=alive_since()).exists()
    user = User.objects.filter(id=user_id, is_active=True).first() if alive else None
    return (user, session_id) if user else None


def _from_api_token(token):
    key_hash = sha256_hex(token)
    found = ApiToken.objects.filter(key_hash=key_hash).values("id", "user_id", "last_used_at").first()
    if not found:
        return None
    # last_used_at is kept to the minute: one write per token per minute, not per request.
    now = timezone.now()
    if found["last_used_at"] is None or found["last_used_at"] < now - timedelta(seconds=60):
        ApiToken.objects.filter(id=found["id"]).update(last_used_at=now)
    return User.objects.filter(id=found["user_id"], is_active=True).first()


def _lookup(find, token):
    """On a replica, a miss is checked again on the primary: it may have a session the
    replica has not replayed yet."""
    found = find(token)
    if not found and replicas.reading():
        replicas.use_primary()
        found = find(token)
    return found


def require_session(view):
    """Account, session and admin endpoints: a JWT whose session is alive."""

    @functools.wraps(view)
    def wrapper(request, *args, **kwargs):
        token = _bearer(request)
        found = _lookup(_from_jwt, token) if token and not token.startswith("tk_") else None
        if not found:
            raise ApiError.unauthorized()
        request.taskly_user, request.taskly_session_id = found
        replicas.note_user(request, request.taskly_user)
        return view(request, *args, **kwargs)

    return wrapper


def require_admin(view):
    @require_session
    @functools.wraps(view)
    def wrapper(request, *args, **kwargs):
        if not request.taskly_user.is_admin:
            raise ApiError(403, "Administrator access required.", code="admin_required")
        return view(request, *args, **kwargs)

    return wrapper


def require_verified(view):
    """Todo endpoints: JWT or personal API token, and a confirmed email."""

    @functools.wraps(view)
    def wrapper(request, *args, **kwargs):
        token = _bearer(request)
        user = None
        if token and token.startswith("tk_"):
            user = _lookup(_from_api_token, token)
        elif token:
            found = _lookup(_from_jwt, token)
            user = found[0] if found else None
        if not user:
            raise ApiError.unauthorized()
        replicas.note_user(request, user)
        if not user.email_verified:
            raise ApiError(403, "Confirm your email address first.", code="email_not_verified")
        request.taskly_user = user
        return view(request, *args, **kwargs)

    return wrapper


def rate_limited(view):
    from .services import rate_limiter

    @functools.wraps(view)
    def wrapper(request, *args, **kwargs):
        retry_after = rate_limiter.check(f"auth|{client_ip(request)}", settings.TASKLY["AUTH_RATE_LIMIT"])
        if retry_after is not None:
            raise ApiError(429, "Too many requests, slow down.", headers={"Retry-After": str(retry_after)})
        return view(request, *args, **kwargs)

    return wrapper
