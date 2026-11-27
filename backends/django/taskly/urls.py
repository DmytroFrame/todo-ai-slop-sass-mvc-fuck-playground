"""Routes of spec/api/openapi.yaml. A trailing slash is optional everywhere."""

from django.urls import re_path

from api.http import ApiError
from api.middleware import methods
from api.views import account, auth, sessions, todos


def route(path, view):
    return re_path(rf"^{path}/?$", view)


def not_found(request, *args, **kwargs):
    return ApiError.not_found().response()


ID = r"(?P<id>[^/]+)"

urlpatterns = [
    route("healthz", methods(GET=account.healthz)),
    route("api/v1/plans", methods(GET=account.plans)),
    # auth
    route("api/v1/auth/signup", methods(POST=auth.signup)),
    route("api/v1/auth/login", methods(POST=auth.login)),
    route("api/v1/auth/refresh", methods(POST=auth.refresh)),
    route("api/v1/auth/verify-email", methods(POST=auth.verify_email)),
    route("api/v1/auth/resend-verification", methods(POST=auth.resend_verification)),
    route("api/v1/auth/password-reset", methods(POST=auth.password_reset)),
    route("api/v1/auth/password-reset/confirm", methods(POST=auth.password_reset_confirm)),
    # sessions
    route("api/v1/sessions", methods(GET=sessions.list_sessions, DELETE=sessions.delete_sessions)),
    route("api/v1/sessions/current", methods(DELETE=sessions.delete_current_session)),
    route(f"api/v1/sessions/{ID}", methods(DELETE=sessions.delete_session)),
    # account
    route("api/v1/me", methods(GET=account.me, PATCH=account.update_me, DELETE=account.delete_me)),
    route("api/v1/me/password", methods(POST=account.change_password)),
    route("api/v1/me/plan", methods(PUT=account.change_plan)),
    route("api/v1/me/tokens", methods(GET=account.list_tokens, POST=account.create_token)),
    route(f"api/v1/me/tokens/{ID}", methods(DELETE=account.delete_token)),
    # todos
    route("api/v1/todos", methods(GET=todos.list_todos, POST=todos.create_todo)),
    route("api/v1/todos/clear-completed", methods(POST=todos.clear_completed)),
    route(f"api/v1/todos/{ID}", methods(GET=todos.get_todo, PATCH=todos.update_todo, DELETE=todos.delete_todo)),
    # admin
    route("api/v1/admin/users", methods(GET=sessions.admin_users)),
    route(f"api/v1/admin/users/{ID}/sessions", methods(DELETE=sessions.admin_delete_user_sessions)),
    route("api/v1/admin/sessions", methods(GET=sessions.admin_sessions)),
    route(f"api/v1/admin/sessions/{ID}", methods(DELETE=sessions.admin_delete_session)),
    # everything else: JSON 404 (also in DEBUG)
    re_path(r"", not_found),
]
