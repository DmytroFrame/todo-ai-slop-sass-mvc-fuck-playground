/*
 * Expands the portable SQL markers documented in db.h for PostgreSQL or SQLite.
 * Markers may nest (@TS(@PLUS(x, '365 days'))); arguments are split on commas
 * outside parentheses and quotes.
 */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "db.h"
#include "util.h"

#define MAX_ARGS 3

static void expand_into(buf_t *out, const char *s, size_t len);

/* Expand `s[0..len)` into a new string. */
static char *expand(const char *s, size_t len) {
    buf_t b;
    buf_init(&b);
    expand_into(&b, s, len);
    return buf_take(&b);
}

/* The text of a quoted literal such as '365 days', without the quotes. */
static char *unquote(const char *arg) {
    size_t n = strlen(arg);
    while (n && isspace((unsigned char)arg[n - 1])) n--;
    while (*arg && isspace((unsigned char)*arg)) arg++, n--;
    if (n >= 2 && arg[0] == '\'' && arg[n - 1] == '\'') return xstrndup(arg + 1, n - 2);
    return xstrndup(arg, n);
}

static void apply(buf_t *out, const char *name, char **a, int argc) {
    bool pg = g_db_engine == DB_POSTGRES;
    if (strcmp(name, "NOW") == 0) {
        buf_append_str(out, pg ? "now()" : "strftime('%Y-%m-%d %H:%M:%f', 'now')");
    } else if (strcmp(name, "TS") == 0 && argc == 1) {
        if (pg) buf_printf(out, "to_char((%s) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')", a[0]);
        else buf_printf(out, "strftime('%%Y-%%m-%%dT%%H:%%M:%%SZ', %s)", a[0]);
    } else if (strcmp(name, "PLUS") == 0 && argc == 2) {
        char *interval = unquote(a[1]);
        if (pg) buf_printf(out, "((%s) + interval '%s')", a[0], interval);
        else buf_printf(out, "strftime('%%Y-%%m-%%d %%H:%%M:%%f', %s, '+%s')", a[0], interval);
        free(interval);
    } else if (strcmp(name, "AGO") == 0 && argc == 1) {
        char *interval = unquote(a[0]);
        if (pg) buf_printf(out, "(now() - interval '%s')", interval);
        else buf_printf(out, "strftime('%%Y-%%m-%%d %%H:%%M:%%f', 'now', '-%s')", interval);
        free(interval);
    } else if (strcmp(name, "IN_SECS") == 0 && argc == 1) {
        if (pg) buf_printf(out, "(now() + make_interval(secs => (%s)::int))", a[0]);
        else buf_printf(out, "strftime('%%Y-%%m-%%d %%H:%%M:%%f', 'now', '+' || (%s) || ' seconds')", a[0]);
    } else if (strcmp(name, "SECS_UNTIL") == 0 && argc == 1) {
        if (pg) buf_printf(out, "CEIL(EXTRACT(EPOCH FROM ((%s) - now())))::int", a[0]);
        else buf_printf(out, "CAST((julianday(%s) - julianday('now')) * 86400.0 + 0.999 AS INTEGER)", a[0]);
    } else if (strcmp(name, "ILIKE") == 0 && argc == 1) {
        if (pg) buf_printf(out, "ILIKE %s", a[0]);
        else buf_printf(out, "LIKE %s ESCAPE '\\'", a[0]);
    } else if (strcmp(name, "FOR_UPDATE") == 0) {
        if (pg) buf_append_str(out, "FOR UPDATE");
    } else if (strcmp(name, "FOR_UPDATE_OF") == 0 && argc == 1) {
        if (pg) buf_printf(out, "FOR UPDATE OF %s", a[0]);
    } else if (strcmp(name, "INT") == 0 && argc == 1) {
        buf_printf(out, pg ? "(%s)::bigint" : "CAST(%s AS INTEGER)", a[0]);
    } else if (strcmp(name, "BOOL") == 0 && argc == 1) {
        buf_printf(out, pg ? "(%s)::boolean" : "CAST(%s AS INTEGER)", a[0]);
    } else if (strcmp(name, "DATE") == 0 && argc == 1) {
        buf_printf(out, pg ? "(%s)::date" : "%s", a[0]);
    } else if (strcmp(name, "DATE_TEXT") == 0 && argc == 1) {
        buf_printf(out, pg ? "to_char(%s, 'YYYY-MM-DD')" : "%s", a[0]);
    } else {
        log_error("sql: unknown marker @%s with %d argument(s)", name, argc);
        buf_printf(out, "@%s", name); /* leave it in: the query fails loudly */
    }
}

static void expand_into(buf_t *out, const char *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        char c = s[i];
        if (c == '\'') { /* copy string literals verbatim */
            size_t j = i + 1;
            while (j < len && s[j] != '\'') j++;
            buf_append(out, s + i, j < len ? j - i + 1 : len - i);
            i = j + 1;
            continue;
        }
        if (c != '@' || i + 1 >= len || !isupper((unsigned char)s[i + 1])) {
            buf_append(out, &c, 1);
            i++;
            continue;
        }
        size_t start = ++i;
        while (i < len && (isupper((unsigned char)s[i]) || s[i] == '_')) i++;
        char *name = xstrndup(s + start, i - start);

        char *args[MAX_ARGS] = {0};
        int argc = 0;
        if (i < len && s[i] == '(') {
            int depth = 0;
            bool quoted = false;
            size_t arg_start = ++i;
            for (; i < len; i++) {
                char ch = s[i];
                if (ch == '\'') quoted = !quoted;
                if (quoted) continue;
                if (ch == '(') depth++;
                else if ((ch == ',' && depth == 0) || (ch == ')' && depth-- == 0)) {
                    if (argc < MAX_ARGS) args[argc++] = expand(s + arg_start, i - arg_start);
                    arg_start = i + 1;
                    if (ch == ')') break;
                }
            }
            i++; /* past ')' */
        }
        apply(out, name, args, argc);
        for (int k = 0; k < argc; k++) free(args[k]);
        free(name);
    }
}

char *db_sql(const char *sql) {
    return expand(sql, strlen(sql));
}
