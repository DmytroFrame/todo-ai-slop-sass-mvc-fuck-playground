"""Health, plans, profile, password, plan switching, API tokens and account deletion."""

from django.db import connection, transaction

from .. import validation
from ..auth import alive_since, require_session, set_refresh_cookie
from ..http import ApiError, Body, no_content, ok
from ..models import ApiToken, Session, Todo, User
from ..security import hash_password, random_token, sha256_hex, verify_password
from ..services import PLANS, PLANS_BY_CODE, plan
from .common import parse_id
from .serializers import token_json, user_json


def healthz(request):
    try:
        with connection.cursor() as cursor:
            cursor.execute("SELECT 1")
        return ok({"status": "ok", "database": "ok"})
    except Exception:  # noqa: BLE001 - any database failure means "degraded"
        return ok({"status": "degraded", "database": "unavailable"}, 503)


def plans(request):
    return ok({"plans": PLANS})


def _me_json(user):
    return {
        **user_json(user),
        "subscription": plan(user.plan),
        "usage": {
            "todos": Todo.objects.filter(owner=user).count(),
            "api_tokens": ApiToken.objects.filter(user=user).count(),
            "sessions": Session.objects.filter(user=user, last_used_at__gt=alive_since()).count(),
        },
    }


def _check_password(user, password):
    stored = User.objects.values_list("password_hash", flat=True).get(id=user.id)
    return verify_password(password, stored)[0]


@require_session
def me(request):
    return ok(_me_json(request.taskly_user))


@require_session
def update_me(request):
    body = Body(request, ("full_name",))
    user = request.taskly_user
    full_name = body.str("full_name")
    if full_name is not None:
        if len(full_name) > 150:
            raise ApiError.field("full_name", "Ensure this field has at most 150 characters.")
        User.objects.filter(id=user.id).update(full_name=full_name)
        user.full_name = full_name
    return ok(_me_json(user))


@require_session
def delete_me(request):
    body = Body(request, ("password",))
    password = body.str("password", required=True)
    user = request.taskly_user
    if not _check_password(user, password):
        raise ApiError.field("password", "Incorrect password.")
    User.objects.filter(id=user.id).delete()  # the database cascades to everything the user owns
    return set_refresh_cookie(no_content(), None)


@require_session
def change_password(request):
    """The current session stays signed in; other sessions end only when asked."""
    body = Body(request, ("current_password", "new_password", "sign_out_other_sessions"))
    current = body.str("current_password", required=True)
    new_password = body.str("new_password", required=True)
    sign_out = body.get("sign_out_other_sessions")
    if sign_out is not None and not isinstance(sign_out, bool):
        raise ApiError.field("sign_out_other_sessions", "Must be a boolean.")
    user = request.taskly_user
    if not _check_password(user, current):
        raise ApiError.field("current_password", "Incorrect password.")
    try:
        validation.password(new_password, user.email)
    except validation.ValidationError as e:
        raise ApiError.field("new_password", str(e)) from None

    signed_out = 0
    with transaction.atomic():
        User.objects.filter(id=user.id).update(password_hash=hash_password(new_password))
        if sign_out:
            signed_out, _ = Session.objects.filter(user=user).exclude(id=request.taskly_session_id).delete()
    return ok({"signed_out_sessions": signed_out})


@require_session
def change_plan(request):
    body = Body(request, ("plan",))
    code = body.str("plan", required=True)
    if code not in PLANS_BY_CODE:
        raise ApiError.field("plan", "Unknown plan.")
    user = request.taskly_user
    User.objects.filter(id=user.id).update(plan=code)
    user.plan = code
    return ok(_me_json(user))


@require_session
def list_tokens(request):
    tokens = ApiToken.objects.filter(user=request.taskly_user).order_by("-created_at", "-id")
    return ok({"results": [token_json(t) for t in tokens]})


@require_session
def create_token(request):
    """The raw key is returned once and only its hash is stored."""
    body = Body(request, ("name",))
    name = body.str("name", required=True).strip()
    if not 1 <= len(name) <= 100:
        raise ApiError.field("name", "Name must be 1-100 characters.")
    user = request.taskly_user
    limit = plan(user.plan)
    with transaction.atomic():
        # Lock the user row so concurrent requests can't exceed the plan limit.
        User.objects.select_for_update().filter(id=user.id).first()
        if ApiToken.objects.filter(user=user).count() >= limit["max_api_tokens"]:
            raise ApiError(
                403,
                f"Your {limit['name']} plan allows up to {limit['max_api_tokens']} API token(s). Upgrade for more.",
                code="plan_limit_reached",
            )
        raw = random_token("tk_")
        token = ApiToken.objects.create(user=user, name=name, key_hash=sha256_hex(raw), key_prefix=raw[:10])
    return ok({**token_json(token), "key": raw}, 201)


@require_session
def delete_token(request, id):
    deleted, _ = ApiToken.objects.filter(id=parse_id(id), user=request.taskly_user).delete()
    if not deleted:
        raise ApiError.not_found()
    return no_content()
