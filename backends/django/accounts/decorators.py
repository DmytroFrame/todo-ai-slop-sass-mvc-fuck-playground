from functools import wraps

from django.contrib.auth.decorators import login_required
from django.shortcuts import redirect


def verified_required(view_func):
    """Require a logged-in user with a confirmed email address."""

    @login_required
    @wraps(view_func)
    def wrapper(request, *args, **kwargs):
        if not request.user.email_verified:
            return redirect("accounts:verify_pending")
        return view_func(request, *args, **kwargs)

    return wrapper
