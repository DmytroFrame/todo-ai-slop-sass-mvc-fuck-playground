import time

from django.conf import settings
from django.contrib import messages
from django.contrib.auth import login, logout
from django.contrib.auth import views as auth_views
from django.contrib.auth.decorators import login_required
from django.shortcuts import get_object_or_404, redirect, render
from django.urls import reverse_lazy
from django.utils.encoding import force_str
from django.utils.http import urlsafe_base64_decode
from django.views.decorators.http import require_POST

from .emails import send_verification_email
from .forms import (
    APITokenForm,
    DeleteAccountForm,
    EmailAuthenticationForm,
    EmailPasswordResetForm,
    ProfileForm,
    SignupForm,
)
from .models import APIToken, User
from .plans import PLANS
from .tokens import email_verification_token

RESEND_COOLDOWN_SECONDS = 60


def signup(request):
    if request.user.is_authenticated:
        return redirect("todos:list")
    form = SignupForm(request.POST or None)
    if request.method == "POST" and form.is_valid():
        user = form.save()
        send_verification_email(user)
        request.session["verification_sent_at"] = time.time()
        login(request, user, backend="django.contrib.auth.backends.ModelBackend")
        return redirect("accounts:verify_pending")
    return render(request, "accounts/signup.html", {"form": form})


class LoginView(auth_views.LoginView):
    template_name = "accounts/login.html"
    authentication_form = EmailAuthenticationForm
    redirect_authenticated_user = True


@login_required
def verify_pending(request):
    if request.user.email_verified:
        return redirect("todos:list")
    if request.method == "POST":
        sent_at = request.session.get("verification_sent_at", 0)
        wait = int(RESEND_COOLDOWN_SECONDS - (time.time() - sent_at))
        if wait > 0:
            messages.warning(request, f"Please wait {wait}s before requesting another email.")
        else:
            send_verification_email(request.user)
            request.session["verification_sent_at"] = time.time()
            messages.success(request, "Verification email sent.")
        return redirect("accounts:verify_pending")
    return render(request, "accounts/verify_pending.html")


def verify_email(request, uidb64, token):
    try:
        user = User.objects.get(pk=force_str(urlsafe_base64_decode(uidb64)))
    except (TypeError, ValueError, OverflowError, User.DoesNotExist):
        user = None

    if user is None or not email_verification_token.check_token(user, token):
        if user is not None and user.email_verified:
            messages.info(request, "Your email is already confirmed.")
            return redirect("todos:list" if request.user.is_authenticated else "accounts:login")
        return render(request, "accounts/verify_invalid.html", status=400)

    user.email_verified = True
    user.save(update_fields=["email_verified"])
    if request.user.is_authenticated and request.user.pk != user.pk:
        logout(request)
    if not request.user.is_authenticated:
        login(request, user, backend="django.contrib.auth.backends.ModelBackend")
    messages.success(request, "Email confirmed. Welcome aboard!")
    return redirect("todos:list")


class PasswordResetView(auth_views.PasswordResetView):
    form_class = EmailPasswordResetForm
    template_name = "accounts/password_reset_form.html"
    email_template_name = "emails/password_reset.txt"
    subject_template_name = "emails/password_reset_subject.txt"
    success_url = reverse_lazy("accounts:password_reset_done")

    def form_valid(self, form):
        self.extra_email_context = {"site_name": settings.SITE_NAME, "site_url": settings.SITE_URL}
        return super().form_valid(form)


class PasswordResetConfirmView(auth_views.PasswordResetConfirmView):
    template_name = "accounts/password_reset_confirm.html"
    success_url = reverse_lazy("accounts:password_reset_complete")

    def form_valid(self, form):
        # Following a link from the inbox proves the user owns the address.
        self.user.email_verified = True
        return super().form_valid(form)


class PasswordChangeView(auth_views.PasswordChangeView):
    template_name = "accounts/password_change.html"
    success_url = reverse_lazy("accounts:settings")

    def form_valid(self, form):
        messages.success(self.request, "Password updated.")
        return super().form_valid(form)


@login_required
def account_settings(request):
    user = request.user
    profile_form = ProfileForm(request.POST or None, instance=user)
    if request.method == "POST" and profile_form.is_valid():
        profile_form.save()
        messages.success(request, "Profile saved.")
        return redirect("accounts:settings")

    return render(
        request,
        "accounts/settings.html",
        {
            "profile_form": profile_form,
            "token_form": APITokenForm(),
            "tokens": user.api_tokens.all(),
            "new_token": request.session.pop("new_api_token", None),
            "delete_form": DeleteAccountForm(user),
        },
    )


@require_POST
@login_required
def token_create(request):
    form = APITokenForm(request.POST)
    limit = request.user.subscription.max_api_tokens
    if request.user.api_tokens.count() >= limit:
        messages.error(request, f"Your plan allows up to {limit} API token(s). Upgrade for more.")
    elif form.is_valid():
        _, raw_key = APIToken.issue(request.user, form.cleaned_data["name"])
        # Shown once on the next page render, never stored in plain text.
        request.session["new_api_token"] = raw_key
    else:
        messages.error(request, "Token name is required.")
    return redirect("accounts:settings")


@require_POST
@login_required
def token_revoke(request, pk):
    token = get_object_or_404(APIToken, pk=pk, user=request.user)
    token.delete()
    messages.success(request, f"Token “{token.name}” revoked.")
    return redirect("accounts:settings")


@login_required
def billing(request):
    if request.method == "POST":
        code = request.POST.get("plan")
        if code not in PLANS:
            messages.error(request, "Unknown plan.")
        elif code != request.user.plan:
            request.user.plan = code
            request.user.save(update_fields=["plan"])
            messages.success(request, f"You're now on the {PLANS[code].name} plan.")
        return redirect("accounts:billing")

    return render(
        request,
        "accounts/billing.html",
        {"plans": PLANS.values(), "todo_count": request.user.todos.count()},
    )


@require_POST
@login_required
def delete_account(request):
    form = DeleteAccountForm(request.user, request.POST)
    if form.is_valid():
        user = request.user
        logout(request)
        user.delete()
        messages.success(request, "Your account has been deleted.")
        return redirect("home")
    messages.error(request, "Incorrect password, account not deleted.")
    return redirect("accounts:settings")
