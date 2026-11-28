"""Signup, login, session refresh, email verification and password reset."""

import logging
from datetime import timedelta

from django.conf import settings
from django.db import IntegrityError, transaction
from django.db.models import Exists, OuterRef, Q
from django.utils import timezone

from .. import validation
from ..auth import (
    alive_since,
    access_token_json,
    client_ip,
    rate_limited,
    require_session,
    set_refresh_cookie,
    start_session,
    user_agent,
)
from ..http import ApiError, Body, no_content, ok
from ..models import EmailToken, Session, User
from ..security import dummy_hash, hash_password, random_token, sha256_hex, verify_password
from ..services import send_mail
from .serializers import user_json

log = logging.getLogger("taskly")
VERIFY_TTL = timedelta(days=3)
RESET_TTL = timedelta(hours=1)
EMAIL_COOLDOWN = timedelta(seconds=60)


def _create_email_token(user, purpose, ttl):
    raw = random_token()
    EmailToken.objects.create(user=user, purpose=purpose, token_hash=sha256_hex(raw), expires_at=timezone.now() + ttl)
    return raw


def _cooldown_left(user, purpose):
    """Seconds until another email of this purpose may be sent (0 = now)."""
    last = EmailToken.objects.filter(user=user, purpose=purpose).order_by("-created_at").first()
    if not last:
        return 0
    left = (last.created_at + EMAIL_COOLDOWN - timezone.now()).total_seconds()
    return max(0, int(-(-left // 1)))  # ceil


def _send_verification(user):
    token = _create_email_token(user, EmailToken.VERIFY, VERIFY_TTL)
    site, app_url = settings.TASKLY["SITE_NAME"], settings.TASKLY["APP_URL"]
    send_mail(
        user.email,
        f"Confirm your email for {site}",
        f"Hi,\n\nThanks for signing up for {site}! Please confirm your email address:\n\n"
        f"{app_url}/verify-email?token={token}\n\n"
        f"If you didn't create an account, you can ignore this email.\n\n— The {site} team",
    )


def _login_response(request, user, status):
    body, refresh = start_session(request, user)
    body["user"] = user_json(user)
    return set_refresh_cookie(ok(body, status), refresh)


@rate_limited
def signup(request):
    body = Body(request, ("email", "password", "full_name"))
    raw_email = body.str("email", required=True)
    password = body.str("password", required=True)
    full_name = body.str("full_name") or ""
    try:
        email = validation.email(raw_email)
    except validation.ValidationError as e:
        raise ApiError.field("email", str(e)) from None
    try:
        validation.password(password, email)
    except validation.ValidationError as e:
        raise ApiError.field("password", str(e)) from None
    if len(full_name) > 150:
        raise ApiError.field("full_name", "Ensure this field has at most 150 characters.")

    password_hash = hash_password(password)
    try:
        with transaction.atomic():
            user = User.objects.create(email=email, password_hash=password_hash, full_name=full_name)
    except IntegrityError:
        raise ApiError.field("email", "An account with this email already exists.", status=409) from None
    _send_verification(user)
    return _login_response(request, user, 201)


@rate_limited
def login(request):
    body = Body(request, ("email", "password"))
    email = body.str("email", required=True).strip().lower()
    password = body.str("password", required=True)
    user = User.objects.filter(email=email).first()
    # Always hash so the response time doesn't reveal whether the email exists.
    valid, needs_rehash = verify_password(password, user.password_hash if user else dummy_hash())
    if not (user and valid and user.is_active):
        raise ApiError(401, "Invalid email or password.")
    updates = {"last_login_at": timezone.now()}
    if needs_rehash:
        updates["password_hash"] = hash_password(password)
    User.objects.filter(id=user.id).update(**updates)
    return _login_response(request, user, 200)


def _refresh_rejected():
    return set_refresh_cookie(ApiError(401, "Invalid or expired session.").response(), None)


@rate_limited
def refresh(request):
    """Rotate the session's refresh token (cookie only). Replaying the previous token ends the session."""
    if not request.META.get("HTTP_X_REQUESTED_WITH"):
        raise ApiError(403, "Missing X-Requested-With header.", code="csrf_check_failed")
    Body(request)  # no body fields are accepted
    token = request.COOKIES.get("taskly_refresh")
    if not token:
        return _refresh_rejected()
    token_hash = sha256_hex(token)

    # One UPDATE, no transaction: the row is locked only while it is updated. A
    # concurrent refresh with the same token re-checks the condition after this one
    # commits, finds the token rotated away and is treated like a replay below.
    fresh = random_token("rt_")
    fresh_hash = sha256_hex(fresh)
    active_user = User.objects.filter(id=OuterRef("user_id"), is_active=True)
    rotated = (
        Session.objects.filter(refresh_token_hash=token_hash, last_used_at__gt=alive_since())
        .filter(Exists(active_user))
        .update(
            previous_refresh_token_hash=token_hash,
            refresh_token_hash=fresh_hash,
            last_used_at=timezone.now(),
            user_agent=user_agent(request),
            ip=client_ip(request),
        )
    )
    if rotated:
        session = Session.objects.values("id", "user_id").get(refresh_token_hash=fresh_hash)
        return set_refresh_cookie(ok(access_token_json(session["user_id"], session["id"])), fresh)

    # Not rotated: an expired session, an inactive user, or a previous (copied) token.
    gone = Session.objects.filter(Q(refresh_token_hash=token_hash) | Q(previous_refresh_token_hash=token_hash))
    for s in gone.values("id", "user_id", "previous_refresh_token_hash"):
        if s["previous_refresh_token_hash"] == token_hash:
            log.warning("refresh token replay for user %s: ended session %s", s["user_id"], s["id"])
    gone.delete()
    return _refresh_rejected()


def _consume_email_token(raw, purpose):
    """Mark a one-time token used (inside the caller's transaction); returns the user or None."""
    token = (
        EmailToken.objects.select_for_update()
        .filter(token_hash=sha256_hex(raw), purpose=purpose, used_at__isnull=True, expires_at__gt=timezone.now())
        .first()
    )
    if not token:
        return None
    EmailToken.objects.filter(id=token.id).update(used_at=timezone.now())
    return User.objects.filter(id=token.user_id).first()


def _invalid_link():
    return ApiError(400, "This link is invalid or has expired.", code="invalid_token")


@rate_limited
def verify_email(request):
    body = Body(request, ("token",))
    token = body.str("token", required=True)
    with transaction.atomic():
        user = _consume_email_token(token, EmailToken.VERIFY)
        if not user:
            raise _invalid_link()
        User.objects.filter(id=user.id).update(email_verified=True)
    user.refresh_from_db()
    return ok({"user": user_json(user)})


@require_session
def resend_verification(request):
    user = request.taskly_user
    if user.email_verified:
        raise ApiError(400, "Your email is already confirmed.", code="already_verified")
    left = _cooldown_left(user, EmailToken.VERIFY)
    if left > 0:
        raise ApiError(429, "Please wait before requesting another email.", headers={"Retry-After": str(left)})
    _send_verification(user)
    return ok({"detail": "Verification email sent."}, 202)


@rate_limited
def password_reset(request):
    """Always 202: never reveals whether the account exists."""
    body = Body(request, ("email",))
    email = body.str("email", required=True).strip().lower()
    user = User.objects.filter(email=email, is_active=True).first()
    if user and _cooldown_left(user, EmailToken.RESET) == 0:
        token = _create_email_token(user, EmailToken.RESET, RESET_TTL)
        site, app_url = settings.TASKLY["SITE_NAME"], settings.TASKLY["APP_URL"]
        send_mail(
            user.email,
            f"Reset your {site} password",
            f"Hi,\n\nSomeone requested a password reset for your {site} account.\n"
            f"To choose a new password, open this link (valid for 1 hour):\n\n"
            f"{app_url}/reset-password?token={token}\n\n"
            f"If it wasn't you, just ignore this email.\n\n— The {site} team",
        )
    return ok({"detail": "If an account exists for that email, a reset link is on its way."}, 202)


@rate_limited
def password_reset_confirm(request):
    """Ends every session: whoever knew the old password may be signed in somewhere."""
    body = Body(request, ("token", "new_password"))
    token = body.str("token", required=True)
    new_password = body.str("new_password", required=True)
    # One transaction: an invalid new password rolls back the token consumption.
    with transaction.atomic():
        user = _consume_email_token(token, EmailToken.RESET)
        if not user:
            raise _invalid_link()
        try:
            validation.password(new_password, user.email)
        except validation.ValidationError as e:
            raise ApiError.field("new_password", str(e)) from None
        # The reset link proves mailbox ownership, so the email counts as verified.
        User.objects.filter(id=user.id).update(password_hash=hash_password(new_password), email_verified=True)
        EmailToken.objects.filter(user=user, purpose=EmailToken.RESET, used_at__isnull=True).update(
            used_at=timezone.now()
        )
        Session.objects.filter(user=user).delete()
    return set_refresh_cookie(no_content(), None)
