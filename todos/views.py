from django.contrib import messages
from django.core.paginator import Paginator
from django.db.models import Q
from django.shortcuts import get_object_or_404, redirect, render
from django.utils.http import url_has_allowed_host_and_scheme
from django.views.decorators.http import require_POST

from accounts.decorators import verified_required

from .forms import QuickAddForm, TodoForm
from .limits import PlanLimitReached, check_can_create_todo
from .models import Todo

STATUS_FILTERS = {
    "all": lambda qs: qs,
    "active": lambda qs: qs.active(),
    "done": lambda qs: qs.done(),
    "overdue": lambda qs: qs.overdue(),
}


def _redirect_back(request):
    """Redirect to a same-site ?next= URL from the form, or the task list."""
    next_url = request.POST.get("next")
    if next_url and url_has_allowed_host_and_scheme(
        next_url, allowed_hosts={request.get_host()}, require_https=request.is_secure()
    ):
        return redirect(next_url)
    return redirect("todos:list")


@verified_required
def todo_list(request):
    status = request.GET.get("status", "active")
    if status not in STATUS_FILTERS:
        status = "active"
    query = request.GET.get("q", "").strip()

    base = Todo.objects.for_user(request.user)
    todos = STATUS_FILTERS[status](base)
    if query:
        todos = todos.filter(Q(title__icontains=query) | Q(notes__icontains=query))

    page = Paginator(todos, 25).get_page(request.GET.get("page"))
    counts = {name: fn(base).count() for name, fn in STATUS_FILTERS.items()}
    plan = request.user.subscription

    return render(
        request,
        "todos/list.html",
        {
            "page": page,
            "status": status,
            "query": query,
            "counts": counts,
            "form": QuickAddForm(),
            "plan": plan,
            "usage": counts["all"],
        },
    )


@require_POST
@verified_required
def todo_quick_add(request):
    form = QuickAddForm(request.POST)
    try:
        check_can_create_todo(request.user)
    except PlanLimitReached as exc:
        messages.error(request, str(exc))
        return redirect("todos:list")
    if form.is_valid():
        todo = form.save(commit=False)
        todo.owner = request.user
        todo.save()
    else:
        messages.error(request, "Task title can't be empty.")
    return redirect("todos:list")


@verified_required
def todo_create(request):
    try:
        check_can_create_todo(request.user)
    except PlanLimitReached as exc:
        messages.error(request, str(exc))
        return redirect("todos:list")

    form = TodoForm(request.POST or None)
    if request.method == "POST" and form.is_valid():
        todo = form.save(commit=False)
        todo.owner = request.user
        todo.save()
        messages.success(request, "Task created.")
        return redirect("todos:list")
    return render(request, "todos/form.html", {"form": form, "is_new": True})


@verified_required
def todo_edit(request, pk):
    todo = get_object_or_404(Todo, pk=pk, owner=request.user)
    form = TodoForm(request.POST or None, instance=todo)
    if request.method == "POST" and form.is_valid():
        form.save()
        messages.success(request, "Task updated.")
        return redirect("todos:list")
    return render(request, "todos/form.html", {"form": form, "todo": todo, "is_new": False})


@require_POST
@verified_required
def todo_toggle(request, pk):
    todo = get_object_or_404(Todo, pk=pk, owner=request.user)
    todo.set_done(not todo.is_done)
    todo.save(update_fields=["is_done", "completed_at", "updated_at"])
    return _redirect_back(request)


@require_POST
@verified_required
def todo_delete(request, pk):
    todo = get_object_or_404(Todo, pk=pk, owner=request.user)
    todo.delete()
    messages.success(request, f"Deleted “{todo.title}”.")
    return _redirect_back(request)


@require_POST
@verified_required
def todo_clear_completed(request):
    deleted, _ = Todo.objects.for_user(request.user).done().delete()
    messages.success(request, f"Removed {deleted} completed task(s).")
    return redirect("todos:list")
