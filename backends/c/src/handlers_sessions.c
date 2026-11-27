/*
 * The caller's sessions (devices) and the admin views of all users and sessions.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "db.h"
#include "handlers.h"
#include "util.h"
#include "validate.h"

#define SESSION_COLUMNS                                                         \
    "s.id, " SQL_TS("s.created_at") " AS created_at, "                          \
    SQL_TS("s.last_used_at") " AS last_used_at, "                               \
    SQL_TS(SESSION_EXPIRES("s.")) " AS expires_at, s.user_agent, s.ip"

static cJSON *session_row_to_json(const db_result_t *r, int row) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", (double)db_int(r, row, "id"));
    cJSON_AddStringToObject(o, "created_at", db_str(r, row, "created_at"));
    cJSON_AddStringToObject(o, "last_used_at", db_str(r, row, "last_used_at"));
    cJSON_AddStringToObject(o, "expires_at", db_str(r, row, "expires_at"));
    cJSON_AddStringToObject(o, "user_agent", db_str(r, row, "user_agent"));
    cJSON_AddStringToObject(o, "ip", db_str(r, row, "ip"));
    return o;
}

static void ids_of(const ctx_t *ctx, char uid[24], char sid[24]) {
    snprintf(uid, 24, "%lld", (long long)ctx->user.id);
    snprintf(sid, 24, "%lld", (long long)ctx->session_id);
}

/* Number of rows a DELETE affected, or -1 on error (already responded 500). */
static long long delete_count(ctx_t *ctx, const char *sql, int nparams, const char *const *params) {
    db_result_t *r = db_query(ctx->db, sql, nparams, params);
    if (!r) {
        respond_server_error(ctx);
        return -1;
    }
    long long n = db_affected(r);
    db_result_free(r);
    return n;
}

/* GET /sessions */
void h_sessions_list(ctx_t *ctx) {
    sessions_purge_expired(ctx, ctx->user.id);
    char uid[24], sid[24];
    ids_of(ctx, uid, sid);
    const char *params[] = {uid};
    db_result_t *r = db_query(ctx->db,
                           "SELECT " SESSION_COLUMNS " FROM sessions s WHERE s.user_id = $1 "
                           "ORDER BY s.last_used_at DESC, s.id DESC",
                           1, params);
    if (!r) {
        respond_server_error(ctx);
        return;
    }
    cJSON *results = cJSON_CreateArray();
    for (int i = 0; i < db_rows(r); i++) {
        cJSON *s = session_row_to_json(r, i);
        cJSON_AddBoolToObject(s, "current", db_int(r, i, "id") == ctx->session_id);
        cJSON_AddItemToArray(results, s);
    }
    db_result_free(r);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemToObject(o, "results", results);
    respond_json(ctx, 200, o);
}

/* DELETE /sessions?keep_current=true|false */
void h_sessions_delete_all(ctx_t *ctx) {
    const char *keep = http_query(ctx->req, "keep_current");
    bool keep_current;
    if (!keep || strcmp(keep, "false") == 0 || strcmp(keep, "0") == 0) {
        keep_current = false;
    } else if (strcmp(keep, "true") == 0 || strcmp(keep, "1") == 0) {
        keep_current = true;
    } else {
        respond_error(ctx, 400, "keep_current must be true or false.");
        return;
    }
    char uid[24], sid[24];
    ids_of(ctx, uid, sid);
    const char *params[] = {uid, sid};
    long long n = keep_current
                      ? delete_count(ctx, "DELETE FROM sessions WHERE user_id = $1 AND id <> $2", 2, params)
                      : delete_count(ctx, "DELETE FROM sessions WHERE user_id = $1", 1, params);
    if (n < 0) return;
    if (!keep_current) session_cookie_set(ctx, NULL);
    respond_deleted(ctx, n);
}

/* DELETE /sessions/current (log out) */
void h_sessions_delete_current(ctx_t *ctx) {
    char uid[24], sid[24];
    ids_of(ctx, uid, sid);
    const char *params[] = {sid};
    if (delete_count(ctx, "DELETE FROM sessions WHERE id = $1", 1, params) < 0) return;
    session_cookie_set(ctx, NULL);
    respond_no_content(ctx);
}

/* DELETE /sessions/:id */
void h_sessions_delete(ctx_t *ctx) {
    char id[24], uid[24], sid[24];
    if (!path_id(ctx, "id", id)) return;
    ids_of(ctx, uid, sid);
    const char *params[] = {id, uid};
    long long n = delete_count(ctx, "DELETE FROM sessions WHERE id = $1 AND user_id = $2", 2, params);
    if (n < 0) return;
    if (n == 0) {
        respond_not_found(ctx);
        return;
    }
    if (strcmp(id, sid) == 0) session_cookie_set(ctx, NULL);
    respond_no_content(ctx);
}

/* ---------------------------------------------------------------- admin */

static cJSON *page_json(long long count, int limit, int offset, cJSON *results) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "count", (double)count);
    cJSON_AddNumberToObject(o, "limit", limit);
    cJSON_AddNumberToObject(o, "offset", offset);
    cJSON_AddItemToObject(o, "results", results);
    return o;
}

/* GET /admin/users?q=&limit=&offset= */
void h_admin_users(ctx_t *ctx) {
    int limit, offset;
    if (!query_paging(ctx, &limit, &offset)) return;
    const char *q = http_query(ctx->req, "q");
    if (q && !utf8_valid(q)) {
        respond_error(ctx, 400, "Invalid search query.");
        return;
    }
    char *pattern = like_pattern(q ? q : "");
    char lim[16], off[16];
    snprintf(lim, sizeof lim, "%d", limit);
    snprintf(off, sizeof off, "%d", offset);
    const char *params[] = {pattern, lim, off};

    db_result_t *count = db_query(ctx->db,
                               "SELECT count(*) AS n FROM users WHERE email @ILIKE($1) OR full_name @ILIKE($1)",
                               1, params);
    db_result_t *rows = count ? db_query(ctx->db,
                                      "SELECT " USER_COLUMNS ", " SQL_TS("last_login_at") " AS last_login_at, "
                                      "(SELECT count(*) FROM sessions s WHERE s.user_id = users.id AND "
                                      SESSION_ALIVE("s.") ") AS session_count "
                                      "FROM users WHERE email @ILIKE($1) OR full_name @ILIKE($1) "
                                      "ORDER BY users.created_at DESC, users.id DESC LIMIT $2 OFFSET $3",
                                      3, params)
                           : NULL;
    if (count && rows) {
        cJSON *results = cJSON_CreateArray();
        for (int i = 0; i < db_rows(rows); i++) {
            user_t u = {0};
            user_from_row(rows, i, &u);
            cJSON *o = user_to_json(&u);
            cJSON_AddBoolToObject(o, "is_active", u.is_active);
            const char *last = db_str(rows, i, "last_login_at");
            if (last) cJSON_AddStringToObject(o, "last_login_at", last);
            else cJSON_AddNullToObject(o, "last_login_at");
            cJSON_AddNumberToObject(o, "session_count", (double)db_int(rows, i, "session_count"));
            cJSON_AddItemToArray(results, o);
            user_free(&u);
        }
        respond_json(ctx, 200, page_json(db_int(count, 0, "n"), limit, offset, results));
    } else {
        respond_server_error(ctx);
    }
    if (count) db_result_free(count);
    if (rows) db_result_free(rows);
    free(pattern);
}

/* DELETE /admin/users/:id/sessions */
void h_admin_delete_user_sessions(ctx_t *ctx) {
    char id[24];
    if (!path_id(ctx, "id", id)) return;
    const char *params[] = {id};
    db_result_t *r = db_query(ctx->db, "SELECT 1 FROM users WHERE id = $1", 1, params);
    if (!r) {
        respond_server_error(ctx);
        return;
    }
    bool exists = db_rows(r) == 1;
    db_result_free(r);
    if (!exists) {
        respond_not_found(ctx);
        return;
    }
    long long n = delete_count(ctx, "DELETE FROM sessions WHERE user_id = $1", 1, params);
    if (n >= 0) respond_deleted(ctx, n);
}

/* GET /admin/sessions?user_id=&limit=&offset= */
void h_admin_sessions(ctx_t *ctx) {
    int limit, offset;
    if (!query_paging(ctx, &limit, &offset)) return;
    const char *user_param = http_query(ctx->req, "user_id");
    int64_t user_id = 0;
    if (user_param && (!parse_int64(user_param, &user_id) || user_id <= 0)) {
        respond_error(ctx, 400, "user_id must be a positive integer.");
        return;
    }
    char uid[24], lim[16], off[16];
    snprintf(uid, sizeof uid, "%lld", (long long)user_id);
    snprintf(lim, sizeof lim, "%d", limit);
    snprintf(off, sizeof off, "%d", offset);
    const char *params[] = {uid, lim, off};

#define ADMIN_SESSION_FILTER "WHERE (@INT($1) = 0 OR s.user_id = @INT($1)) AND " SESSION_ALIVE("s.")
    db_result_t *count = db_query(ctx->db, "SELECT count(*) AS n FROM sessions s " ADMIN_SESSION_FILTER, 1, params);
    db_result_t *rows = count ? db_query(ctx->db,
                                      "SELECT " SESSION_COLUMNS ", u.id AS user_id, u.email "
                                      "FROM sessions s JOIN users u ON u.id = s.user_id " ADMIN_SESSION_FILTER
                                      " ORDER BY s.last_used_at DESC, s.id DESC LIMIT $2 OFFSET $3",
                                      3, params)
                           : NULL;
#undef ADMIN_SESSION_FILTER
    if (count && rows) {
        cJSON *results = cJSON_CreateArray();
        for (int i = 0; i < db_rows(rows); i++) {
            cJSON *s = session_row_to_json(rows, i);
            cJSON *user = cJSON_AddObjectToObject(s, "user");
            cJSON_AddNumberToObject(user, "id", (double)db_int(rows, i, "user_id"));
            cJSON_AddStringToObject(user, "email", db_str(rows, i, "email"));
            cJSON_AddItemToArray(results, s);
        }
        respond_json(ctx, 200, page_json(db_int(count, 0, "n"), limit, offset, results));
    } else {
        respond_server_error(ctx);
    }
    if (count) db_result_free(count);
    if (rows) db_result_free(rows);
}

/* DELETE /admin/sessions/:id */
void h_admin_delete_session(ctx_t *ctx) {
    char id[24];
    if (!path_id(ctx, "id", id)) return;
    const char *params[] = {id};
    long long n = delete_count(ctx, "DELETE FROM sessions WHERE id = $1", 1, params);
    if (n < 0) return;
    if (n == 0) respond_not_found(ctx);
    else respond_no_content(ctx);
}
