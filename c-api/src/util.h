#ifndef TASKLY_UTIL_H
#define TASKLY_UTIL_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Growable byte buffer, always NUL-terminated. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} buf_t;

void buf_init(buf_t *b);
void buf_free(buf_t *b);
void buf_append(buf_t *b, const void *data, size_t len);
void buf_append_str(buf_t *b, const char *s);
void buf_printf(buf_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Detach the buffer contents; caller frees. */
char *buf_take(buf_t *b);

void *xmalloc(size_t n);
void *xcalloc(size_t count, size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

bool str_eq_nocase(const char *a, const char *b);
void str_tolower(char *s);
char *str_trim(char *s);

/* Strict integer parsing: whole string must be a base-10 number in range. */
bool parse_int64(const char *s, int64_t *out);

/* Current UNIX time in seconds and monotonic milliseconds. */
int64_t now_unix(void);
double now_monotonic_ms(void);

/* Logging to stderr with timestamp. */
void log_info(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
