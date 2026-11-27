#ifndef TASKLY_VALIDATE_H
#define TASKLY_VALIDATE_H

#include <stdbool.h>
#include <stddef.h>

bool utf8_valid(const char *s);
/* Number of code points (assumes valid UTF-8). */
size_t utf8_length(const char *s);

/* Lowercases a valid address in place; returns an error message or NULL. */
const char *validate_email(char *email);
/* Returns an error message or NULL. */
const char *validate_password(const char *password, const char *email);
/* Strict YYYY-MM-DD with a real calendar date. */
bool validate_date(const char *s);

#endif
