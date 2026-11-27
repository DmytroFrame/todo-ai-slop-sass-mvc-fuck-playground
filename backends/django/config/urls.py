from django.contrib import admin
from django.http import JsonResponse
from django.shortcuts import redirect, render
from django.urls import include, path

from accounts.plans import PLANS


def home(request):
    if request.user.is_authenticated:
        return redirect("todos:list")
    return render(request, "home.html", {"plans": PLANS.values()})


def healthz(request):
    return JsonResponse({"status": "ok"})


urlpatterns = [
    path("", home, name="home"),
    path("healthz/", healthz, name="healthz"),
    path("admin/", admin.site.urls),
    path("accounts/", include("accounts.urls")),
    path("app/", include("todos.urls")),
    path("api/v1/", include("todos.api_urls")),
]
