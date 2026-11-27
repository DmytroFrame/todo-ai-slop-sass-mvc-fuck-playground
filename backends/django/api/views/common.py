"""Query helpers shared by the views."""

from ..http import ApiError


def parse_id(raw):
    """A positive integer path id; anything else is a 404."""
    if not raw.isascii() or not raw.isdigit() or int(raw) <= 0:
        raise ApiError.not_found()
    return int(raw)


def _query_int(request, name, default, minimum, maximum):
    raw = request.GET.get(name)
    if raw is None:
        return default
    try:
        value = int(raw)
    except ValueError:
        raise ApiError(400, "limit and offset must be integers.") from None
    return min(max(value, minimum), maximum)


def paging(request):
    """limit (default 50, clamped to 1..100) and offset."""
    return _query_int(request, "limit", 50, 1, 100), _query_int(request, "offset", 0, 0, 1_000_000_000)
