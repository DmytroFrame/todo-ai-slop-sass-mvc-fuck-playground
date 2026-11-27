"""
Minimal JSON REST API on plain Django.

Authentication: `Authorization: Bearer <token>` with a personal API token
created on the account settings page. Requires a verified email.

    GET    /api/v1/todos/?status=active|done|all|overdue
    POST   /api/v1/todos/
    GET    /api/v1/todos/<id>/
    PATCH  /api/v1/todos/<id>/
    DELETE /api/v1/todos/<id>/
"""

import json
from functools import wraps

from django.http import HttpResponse, JsonResponse
from django.views.decorators.csrf import csrf_exempt

from accounts.models import APIToken

from .forms import TodoForm
from .limits import PlanLimitReached, check_can_create_todo
from .models import Todo
from .views import STATUS_FILTERS

PRIORITY_BY_NAME = {label.lower(): value for value, label in Todo.Priority.choices}
WRITABLE_FIELDS = ("title", "notes", "priority", "due_date", "is_done")
MAX_PAGE_SIZE = 100


def error(message, status, **extra):
    return JsonResponse({"error": message, **extra}, status=status)


def api_view(methods):
    """Token auth, CSRF exemption and method dispatch for API endpoints."""

    def decorator(view_func):
        @csrf_exempt
        @wraps(view_func)
        def wrapper(request, *args, **kwargs):
            if request.method not in methods:
                response = error("Method not allowed.", 405)
                response["Allow"] = ", ".join(methods)
                return response

            scheme, _, raw_key = request.headers.get("Authorization", "").partition(" ")
            user = APIToken.authenticate(raw_key.strip()) if scheme.lower() == "bearer" else None
            if user is None:
                response = error("Invalid or missing API token.", 401)
                response["WWW-Authenticate"] = "Bearer"
                return response
            if not user.email_verified:
                return error("Confirm your email address to use the API.", 403)

            request.user = user
            return view_func(request, *args, **kwargs)

        return wrapper

    return decorator


def parse_body(request):
    try:
        data = json.loads(request.body or b"{}")
    except (json.JSONDecodeError, UnicodeDecodeError):
        return None, error("Request body must be valid JSON.", 400)
    if not isinstance(data, dict):
        return None, error("Request body must be a JSON object.", 400)
    unknown = set(data) - set(WRITABLE_FIELDS)
    if unknown:
        return None, error("Unknown fields.", 400, fields=sorted(unknown))
    return data, None


def save_todo(data, instance):
    """Validate API data through TodoForm and save. Returns (todo, error_response)."""
    data = dict(data)
    if isinstance(data.get("priority"), str):
        priority = PRIORITY_BY_NAME.get(data["priority"].lower())
        if priority is None:
            return None, error("Invalid data.", 400, fields={"priority": ["Use low, medium or high."]})
        data["priority"] = priority

    is_done = data.pop("is_done", None)
    if is_done is not None and not isinstance(is_done, bool):
        return None, error("Invalid data.", 400, fields={"is_done": ["Must be a boolean."]})

    # Start from current values so PATCH only changes the provided fields.
    form_data = {name: getattr(instance, name) for name in TodoForm.Meta.fields if instance.pk}
    form_data.update(data)
    form = TodoForm(form_data, instance=instance)
    if not form.is_valid():
        return None, error("Invalid data.", 400, fields=form.errors.get_json_data())

    todo = form.save(commit=False)
    if is_done is not None and is_done != todo.is_done:
        todo.set_done(is_done)
    todo.save()
    return todo, None


@api_view(["GET", "POST"])
def todo_collection(request):
    if request.method == "POST":
        try:
            check_can_create_todo(request.user)
        except PlanLimitReached as exc:
            return error(str(exc), 403, code="plan_limit_reached")
        data, err = parse_body(request)
        if err:
            return err
        todo, err = save_todo(data, Todo(owner=request.user))
        if err:
            return err
        return JsonResponse(todo.to_dict(), status=201)

    status = request.GET.get("status", "all")
    if status not in STATUS_FILTERS:
        return error("Invalid status filter.", 400, allowed=list(STATUS_FILTERS))
    try:
        limit = min(max(int(request.GET.get("limit", 50)), 1), MAX_PAGE_SIZE)
        offset = max(int(request.GET.get("offset", 0)), 0)
    except ValueError:
        return error("limit and offset must be integers.", 400)

    todos = STATUS_FILTERS[status](Todo.objects.for_user(request.user))
    return JsonResponse(
        {
            "count": todos.count(),
            "limit": limit,
            "offset": offset,
            "results": [todo.to_dict() for todo in todos[offset : offset + limit]],
        }
    )


@api_view(["GET", "PATCH", "DELETE"])
def todo_detail(request, pk):
    todo = Todo.objects.for_user(request.user).filter(pk=pk).first()
    if todo is None:
        return error("Not found.", 404)

    if request.method == "DELETE":
        todo.delete()
        return HttpResponse(status=204)

    if request.method == "PATCH":
        data, err = parse_body(request)
        if err:
            return err
        todo, err = save_todo(data, todo)
        if err:
            return err

    return JsonResponse(todo.to_dict())
