"""Input rules from spec/README.md §3 (same as the C and Rust backends)."""

import calendar
import re

INVALID_EMAIL = "Enter a valid email address."
_FORBIDDEN_EMAIL_CHARS = set('<>()[]\\,;:"')
_DATE = re.compile(r"^\d{4}-\d{2}-\d{2}$")

COMMON_PASSWORDS = {
    "password", "password1", "password123", "12345678", "123456789", "1234567890",
    "qwerty123", "qwertyuiop", "iloveyou", "11111111", "abc12345", "letmein1",
    "welcome1", "admin123", "passw0rd", "sunshine", "football", "baseball",
}


class ValidationError(ValueError):
    pass


def email(raw):
    """Returns the normalized (trimmed, lowercased) address or raises ValidationError."""
    value = raw.strip().lower()
    if not 3 <= len(value) <= 254 or value.count("@") != 1:
        raise ValidationError(INVALID_EMAIL)
    local, domain = value.split("@")
    dot = domain.rfind(".")
    if not local or ".." in domain or dot <= 0 or dot == len(domain) - 1:
        raise ValidationError(INVALID_EMAIL)
    if any(c.isspace() or ord(c) < 32 or ord(c) == 127 or c in _FORBIDDEN_EMAIL_CHARS for c in value):
        raise ValidationError(INVALID_EMAIL)
    return value


def password(value, email_address=None):
    if len(value) < 8:
        raise ValidationError("Password must contain at least 8 characters.")
    if len(value) > 1024:
        raise ValidationError("Password is too long.")
    if value.isascii() and value.isdigit():
        raise ValidationError("Password can't be entirely numeric.")
    if value.lower() in COMMON_PASSWORDS:
        raise ValidationError("This password is too common.")
    if email_address:
        local = email_address.split("@")[0].lower()
        lowered = value.lower()
        if (len(local) >= 4 and local in lowered) or lowered == email_address.lower():
            raise ValidationError("Password is too similar to the email address.")


def date(value):
    """Strict YYYY-MM-DD with a real calendar date."""
    if not isinstance(value, str) or not _DATE.match(value):
        return False
    year, month, day = int(value[:4]), int(value[5:7]), int(value[8:])
    return year >= 1 and 1 <= month <= 12 and 1 <= day <= calendar.monthrange(year, month)[1]
