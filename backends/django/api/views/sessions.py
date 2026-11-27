"""The caller's sessions and the admin views of all users and sessions."""

from django.db.models import Count, Q

from ..auth import alive_since, require_admin, require_session, set_refresh_cookie
from ..http import ApiError, no_content, ok, ts
from ..models import Session, User
from .common import paging, parse_id
from .serializers import page_json, session_json, user_json


@require_session
def list_sessions(request):
    user, current = request.taskly_user, request.taskly_session_id
    Session.objects.filter(user=user, last_used_at__lte=alive_since()).delete()
    sessions = Session.objects.filter(user=user).order_by("-last_used_at", "-id")
    return ok({"results": [{**session_json(s), "current": s.id == current} for s in sessions]})


@require_session
def delete_sessions(request):
    keep = request.GET.get("keep_current")
    if keep in (None, "false", "0"):
        keep_current = False
    elif keep in ("true", "1"):
        keep_current = True
    else:
        raise ApiError(400, "keep_current must be true or false.")
    sessions = Session.objects.filter(user=request.taskly_user)
    if keep_current:
        sessions = sessions.exclude(id=request.taskly_session_id)
    deleted, _ = sessions.delete()
    response = ok({"deleted": deleted})
    return response if keep_current else set_refresh_cookie(response, None)


@require_session
def delete_current_session(request):
    Session.objects.filter(id=request.taskly_session_id).delete()
    return set_refresh_cookie(no_content(), None)


@require_session
def delete_session(request, id):
    session_id = parse_id(id)
    deleted, _ = Session.objects.filter(id=session_id, user=request.taskly_user).delete()
    if not deleted:
        raise ApiError.not_found()
    response = no_content()
    return set_refresh_cookie(response, None) if session_id == request.taskly_session_id else response


# ------------------------------------------------------------------- admin


@require_admin
def admin_users(request):
    limit, offset = paging(request)
    q = request.GET.get("q", "")
    users = User.objects.filter(Q(email__icontains=q) | Q(full_name__icontains=q))
    count = users.count()
    rows = users.annotate(
        session_count=Count("sessions", filter=Q(sessions__last_used_at__gt=alive_since()))
    ).order_by("-created_at", "-id")[offset : offset + limit]
    results = [
        {
            **user_json(u),
            "is_active": u.is_active,
            "last_login_at": ts(u.last_login_at),
            "session_count": u.session_count,
        }
        for u in rows
    ]
    return ok(page_json(count, limit, offset, results))


@require_admin
def admin_delete_user_sessions(request, id):
    user_id = parse_id(id)
    if not User.objects.filter(id=user_id).exists():
        raise ApiError.not_found()
    deleted, _ = Session.objects.filter(user_id=user_id).delete()
    return ok({"deleted": deleted})


@require_admin
def admin_sessions(request):
    limit, offset = paging(request)
    sessions = Session.objects.filter(last_used_at__gt=alive_since()).select_related("user")
    raw_user = request.GET.get("user_id")
    if raw_user is not None:
        if not raw_user.isdigit() or int(raw_user) <= 0:
            raise ApiError(400, "user_id must be a positive integer.")
        sessions = sessions.filter(user_id=int(raw_user))
    count = sessions.count()
    rows = sessions.order_by("-last_used_at", "-id")[offset : offset + limit]
    results = [{**session_json(s), "user": {"id": s.user.id, "email": s.user.email}} for s in rows]
    return ok(page_json(count, limit, offset, results))


@require_admin
def admin_delete_session(request, id):
    deleted, _ = Session.objects.filter(id=parse_id(id)).delete()
    if not deleted:
        raise ApiError.not_found()
    return no_content()
