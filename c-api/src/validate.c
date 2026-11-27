#include "validate.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

#define MIN_PASSWORD_LENGTH 8
#define MAX_PASSWORD_LENGTH 1024

static const char *const COMMON_PASSWORDS[] = {
    "password", "password1", "password123", "12345678", "123456789", "1234567890",
    "qwerty123", "qwertyuiop", "iloveyou", "11111111", "abc12345", "letmein1",
    "welcome1", "admin123", "passw0rd", "sunshine", "football", "baseball",
};

bool utf8_valid(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        if (*p < 0x80) {
            p++;
            continue;
        }
        int n;
        uint32_t cp;
        if ((*p & 0xE0) == 0xC0) { n = 1; cp = *p & 0x1F; }
        else if ((*p & 0xF0) == 0xE0) { n = 2; cp = *p & 0x0F; }
        else if ((*p & 0xF8) == 0xF0) { n = 3; cp = *p & 0x07; }
        else return false;
        for (int i = 1; i <= n; i++) {
            if ((p[i] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        /* Reject overlong encodings, surrogates and out-of-range code points. */
        if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) ||
            (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
            return false;
        }
        p += n + 1;
    }
    return true;
}

size_t utf8_length(const char *s) {
    size_t n = 0;
    for (; *s; s++) {
        if (((unsigned char)*s & 0xC0) != 0x80) n++;
    }
    return n;
}

const char *validate_email(char *email) {
    size_t len = strlen(email);
    if (len < 3 || len > 254) return "Enter a valid email address.";
    const char *at = strchr(email, '@');
    if (!at || at == email || strchr(at + 1, '@')) return "Enter a valid email address.";
    const char *domain = at + 1;
    const char *dot = strrchr(domain, '.');
    if (!dot || dot == domain || dot[1] == '\0' || strstr(domain, "..")) {
        return "Enter a valid email address.";
    }
    for (const char *p = email; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 0x20 || c == 0x7f || strchr("<>()[]\\,;:\"", c)) return "Enter a valid email address.";
    }
    str_tolower(email);
    return NULL;
}

const char *validate_password(const char *password, const char *email) {
    size_t len = strlen(password);
    if (len < MIN_PASSWORD_LENGTH) return "Password must contain at least 8 characters.";
    if (len > MAX_PASSWORD_LENGTH) return "Password is too long.";

    bool all_digits = true;
    for (const char *p = password; *p; p++) {
        if (!isdigit((unsigned char)*p)) all_digits = false;
    }
    if (all_digits) return "Password can't be entirely numeric.";

    for (size_t i = 0; i < sizeof COMMON_PASSWORDS / sizeof COMMON_PASSWORDS[0]; i++) {
        if (str_eq_nocase(password, COMMON_PASSWORDS[i])) return "This password is too common.";
    }

    if (email) {
        const char *at = strchr(email, '@');
        size_t local_len = at ? (size_t)(at - email) : strlen(email);
        if (local_len >= 4) {
            char *local = xstrndup(email, local_len);
            char *lower = xstrdup(password);
            str_tolower(lower);
            bool similar = strstr(lower, local) != NULL || str_eq_nocase(password, email);
            free(local);
            free(lower);
            if (similar) return "Password is too similar to the email address.";
        }
    }
    return NULL;
}

bool validate_date(const char *s) {
    if (strlen(s) != 10 || s[4] != '-' || s[7] != '-') return false;
    for (int i = 0; i < 10; i++) {
        if (i != 4 && i != 7 && !isdigit((unsigned char)s[i])) return false;
    }
    int y, m, d;
    if (sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3) return false;
    if (y < 1 || m < 1 || m > 12 || d < 1) return false;
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int max = days[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) max = 29;
    return d <= max;
}
