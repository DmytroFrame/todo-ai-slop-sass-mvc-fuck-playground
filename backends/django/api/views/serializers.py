"""JSON shapes from spec/api/openapi.yaml."""

from ..auth import SESSION_IDLE
from ..http import ts
from ..models import Todo


def user_json(user):
    return {
        "id": user.id,
        "email": user.email,
        "full_name": user.full_name,
        "email_verified": user.email_verified,
        "plan": user.plan,
        "is_admin": user.is_admin,
        "created_at": ts(user.created_at),
    }


def session_json(session):
    return {
        "id": session.id,
        "created_at": ts(session.created_at),
        "last_used_at": ts(session.last_used_at),
        "expires_at": ts(session.last_used_at + SESSION_IDLE),
        "user_agent": session.user_agent,
        "ip": session.ip,
    }


def token_json(token):
    return {
        "id": token.id,
        "name": token.name,
        "prefix": token.key_prefix,
        "created_at": ts(token.created_at),
        "last_used_at": ts(token.last_used_at),
    }


def todo_json(todo):
    return {
        "id": todo.id,
        "title": todo.title,
        "notes": todo.notes,
        "priority": Todo.PRIORITIES.get(todo.priority, "medium"),
        "due_date": todo.due_date.isoformat() if todo.due_date else None,
        "is_done": todo.is_done,
        "completed_at": ts(todo.completed_at),
        "created_at": ts(todo.created_at),
        "updated_at": ts(todo.updated_at),
    }


def page_json(count, limit, offset, results):
    return {"count": count, "limit": limit, "offset": offset, "results": results}
