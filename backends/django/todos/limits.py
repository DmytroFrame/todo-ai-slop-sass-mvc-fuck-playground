class PlanLimitReached(Exception):
    pass


def check_can_create_todo(user):
    """Raise PlanLimitReached if the user's plan doesn't allow another task."""
    limit = user.subscription.max_todos
    if limit is not None and user.todos.count() >= limit:
        raise PlanLimitReached(
            f"Your {user.subscription.name} plan allows up to {limit} tasks. "
            "Upgrade to Pro or delete some tasks."
        )
