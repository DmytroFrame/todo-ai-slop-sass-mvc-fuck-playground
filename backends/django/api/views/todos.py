"""Todo CRUD. JWT or personal API token; requires a verified email."""

from datetime import date

from django.db import transaction
from django.db.models import F, Q
from django.utils import timezone

from .. import validation
from ..auth import require_verified
from ..http import ApiError, Body, is_valid_text, no_content, ok
from ..models import Todo, User
from ..services import plan
from .common import paging, parse_id
from .serializers import page_json, todo_json

WRITABLE = ("title", "notes", "priority", "due_date", "is_done")
PRIORITY_CODES = {name: code for code, name in Todo.PRIORITIES.items()}
STATUSES = ["all", "active", "done", "overdue"]
ORDER = ("is_done", "-priority", F("due_date").asc(nulls_last=True), "-created_at", "-id")


def _apply(todo, body):
    """Overlay the fields present in `body` and validate, collecting every error."""
    errors = {}

    def add(field, message):
        errors.setdefault(field, []).append(message)

    if "title" in body:
        value = body.get("title")
        if isinstance(value, str) and is_valid_text(value):
            todo.title = value
        else:
            add("title", "Must be a string.")
    if "title" not in errors:
        if not todo.title or not todo.title.strip():
            add("title", "This field is required.")
        elif len(todo.title) > 200:
            add("title", "Ensure this field has at most 200 characters.")

    if "notes" in body:
        value = body.get("notes")
        if value is None:
            todo.notes = ""
        elif not isinstance(value, str) or not is_valid_text(value):
            add("notes", "Must be a string.")
        elif len(value) > 10_000:
            add("notes", "Notes are too long.")
        else:
            todo.notes = value

    if "priority" in body:
        value = body.get("priority")
        code = PRIORITY_CODES.get(value.lower()) if isinstance(value, str) else None
        if code:
            todo.priority = code
        else:
            add("priority", "Use low, medium or high.")

    if "due_date" in body:
        value = body.get("due_date")
        if value is None:
            todo.due_date = None
        elif validation.date(value):
            todo.due_date = date.fromisoformat(value)
        else:
            add("due_date", "Enter a valid date (YYYY-MM-DD).")

    if "is_done" in body:
        value = body.get("is_done")
        if isinstance(value, bool):
            if value != todo.is_done:
                todo.completed_at = timezone.now() if value else None
            todo.is_done = value
        else:
            add("is_done", "Must be a boolean.")

    if errors:
        raise ApiError.fields(errors)


@require_verified
def list_todos(request):
    status = request.GET.get("status", "all")
    if status not in STATUSES:
        raise ApiError(400, "Invalid status filter.", allowed=STATUSES)
    limit, offset = paging(request)
    todos = Todo.objects.filter(owner=request.taskly_user)
    if status == "active":
        todos = todos.filter(is_done=False)
    elif status == "done":
        todos = todos.filter(is_done=True)
    elif status == "overdue":
        todos = todos.filter(is_done=False, due_date__lt=timezone.now().date())
    q = request.GET.get("q")
    if q:
        todos = todos.filter(Q(title__icontains=q) | Q(notes__icontains=q))
    count = todos.count()
    rows = todos.order_by(*ORDER)[offset : offset + limit]
    return ok(page_json(count, limit, offset, [todo_json(t) for t in rows]))


@require_verified
def create_todo(request):
    body = Body(request, WRITABLE)
    user = request.taskly_user
    todo = Todo(owner=user, title="")
    _apply(todo, body)
    limit = plan(user.plan)
    with transaction.atomic():
        # Lock the user row so concurrent creates can't exceed the plan limit.
        User.objects.select_for_update().filter(id=user.id).first()
        if limit["max_todos"] is not None and Todo.objects.filter(owner=user).count() >= limit["max_todos"]:
            raise ApiError(
                403,
                f"Your {limit['name']} plan allows up to {limit['max_todos']} tasks. "
                "Upgrade to Pro or delete some tasks.",
                code="plan_limit_reached",
            )
        now = timezone.now()
        todo.created_at = todo.updated_at = now
        todo.save(force_insert=True)
    return ok(todo_json(todo), 201)


def _own_todo(request, raw_id):
    todo = Todo.objects.filter(id=parse_id(raw_id), owner=request.taskly_user).first()
    if not todo:
        raise ApiError.not_found()
    return todo


@require_verified
def get_todo(request, id):
    return ok(todo_json(_own_todo(request, id)))


@require_verified
def update_todo(request, id):
    body = Body(request, WRITABLE)
    todo = _own_todo(request, id)
    _apply(todo, body)
    todo.updated_at = timezone.now()
    todo.save(update_fields=["title", "notes", "priority", "due_date", "is_done", "completed_at", "updated_at"])
    return ok(todo_json(todo))


@require_verified
def delete_todo(request, id):
    deleted, _ = Todo.objects.filter(id=parse_id(id), owner=request.taskly_user).delete()
    if not deleted:
        raise ApiError.not_found()
    return no_content()


@require_verified
def clear_completed(request):
    deleted, _ = Todo.objects.filter(owner=request.taskly_user, is_done=True).delete()
    return ok({"deleted": deleted})
