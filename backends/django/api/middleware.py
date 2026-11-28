"""Cross-cutting HTTP behaviour from spec/README.md §6."""

import logging
import time

from django.conf import settings
from django.core.exceptions import RequestDataTooBig
from django.db import connection
from django.http import HttpResponse, JsonResponse

from . import replicas, timing
from .auth import client_ip
from .http import ApiError

log = logging.getLogger("taskly")
DRAIN_LIMIT = 8 * 1024 * 1024


def _drain(request):
    """Read and discard a rejected body so the client gets our 413 instead of a reset."""
    try:
        length = int(request.META.get("CONTENT_LENGTH") or 0)
    except ValueError:
        return
    if 0 < length <= DRAIN_LIMIT:
        stream = request.META["wsgi.input"]
        while length > 0 and (chunk := stream.read(min(65536, length))):
            length -= len(chunk)


class ApiMiddleware:
    """JSON errors, body limit, security headers, CORS and a one-line request log."""

    def __init__(self, get_response):
        self.get_response = get_response

    def __call__(self, request):
        started = time.monotonic()
        replicas.start(request)
        if settings.TASKLY["SERVER_TIMING"]:
            timing.reset()
            with connection.execute_wrapper(timing.db_wrapper):
                response = self._handle(request)
            response["Server-Timing"] = timing.header(time.monotonic() - started)
        else:
            response = self._handle(request)
        log.info(
            "%s %s %s %d %.1fms",
            client_ip(request),
            request.method,
            request.path,
            response.status_code,
            (time.monotonic() - started) * 1000,
        )
        return response

    def _handle(self, request):
        try:
            length = int(request.META.get("CONTENT_LENGTH") or 0)
        except ValueError:
            length = 0
        if length > settings.TASKLY["MAX_BODY_BYTES"]:
            _drain(request)
            response = ApiError(413, "Request body too large.").response()
            response["Connection"] = "close"
        else:
            response = self.get_response(request)

        response["X-Content-Type-Options"] = "nosniff"
        response["Cache-Control"] = "no-store"
        self._cors(request, response)
        return response

    def process_exception(self, request, exception):
        if isinstance(exception, ApiError):
            return exception.response()
        if isinstance(exception, RequestDataTooBig):
            return ApiError(413, "Request body too large.").response()
        log.exception("unhandled error on %s %s", request.method, request.path)
        return JsonResponse({"error": "Internal server error."}, status=500)

    @staticmethod
    def _cors(request, response):
        allowed = settings.TASKLY["CORS_ALLOW_ORIGIN"]
        origin = request.META.get("HTTP_ORIGIN")
        if not allowed or not origin or allowed not in ("*", origin):
            return
        response["Access-Control-Allow-Origin"] = "*" if allowed == "*" else origin
        response["Vary"] = "Origin"
        response["Access-Control-Allow-Headers"] = "Authorization, Content-Type"
        response["Access-Control-Allow-Methods"] = "GET, POST, PUT, PATCH, DELETE, OPTIONS"
        response["Access-Control-Max-Age"] = "600"


def methods(**handlers):
    """Dispatch one path to per-method views: methods(GET=list, POST=create).
    HEAD uses GET; OPTIONS answers 204; anything else is a JSON 405 with Allow."""
    allow = ", ".join(handlers)

    def view(request, *args, **kwargs):
        method = "GET" if request.method == "HEAD" else request.method
        handler = handlers.get(method)
        if handler:
            return handler(request, *args, **kwargs)
        if request.method == "OPTIONS":
            response = HttpResponse(status=204)
        else:
            response = ApiError(405, "Method not allowed.").response()
        response["Allow"] = allow
        return response

    return view
