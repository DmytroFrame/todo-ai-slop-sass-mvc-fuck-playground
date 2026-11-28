/*
 * Routing, authentication, sessions and shared request/response helpers.
 */
#include "app.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "config.h"
#include "crypto.h"
#include "db.h"
#include "handlers.h"
#include "jwt.h"
#include "ratelimit.h"
#include "util.h"
#include "validate.h"

#define API "/api/v1"

enum {
    F_NONE = 0,
    F_AUTH_JWT = 1 << 0,      /* requires an access token (JWT) with a live session */
    F_AUTH_ANY = 1 << 1,      /* JWT or personal API token */
    F_VERIFIED = 1 << 2,      /* requires a confirmed email */
    F_RATE_LIMITED = 1 << 3,  /* auth endpoints: per-IP limit */
    F_ADMIN = 1 << 4,         /* requires users.is_admin */
};

typedef void (*handler_fn)(ctx_t *ctx);

typedef struct {
    const char *method;
    const char *pattern;  /* segments starting with ':' capture path params */
    handler_fn handler;
    int flags;
} route_t;

/* First match wins: static segments are listed before ':id' captures. */
static const route_t ROUTES[] = {
    {"GET", "/healthz", h_healthz, F_NONE},
    {"GET", API "/plans", h_plans, F_NONE},

    {"POST", API "/auth/signup", h_signup, F_RATE_LIMITED},
    {"POST", API "/auth/login", h_login, F_RATE_LIMITED},
    {"POST", API "/auth/refresh", h_refresh, F_RATE_LIMITED},
    {"POST", API "/auth/verify-email", h_verify_email, F_RATE_LIMITED},
    {"POST", API "/auth/resend-verification", h_resend_verification, F_AUTH_JWT},
    {"POST", API "/auth/password-reset", h_password_reset, F_RATE_LIMITED},
    {"POST", API "/auth/password-reset/confirm", h_password_reset_confirm, F_RATE_LIMITED},

    {"GET", API "/sessions", h_sessions_list, F_AUTH_JWT},
    {"DELETE", API "/sessions", h_sessions_delete_all, F_AUTH_JWT},
    {"DELETE", API "/sessions/current", h_sessions_delete_current, F_AUTH_JWT},
    {"DELETE", API "/sessions/:id", h_sessions_delete, F_AUTH_JWT},

    {"GET", API "/me", h_me, F_AUTH_JWT},
    {"PATCH", API "/me", h_me_update, F_AUTH_JWT},
    {"DELETE", API "/me", h_me_delete, F_AUTH_JWT},
    {"POST", API "/me/password", h_me_password, F_AUTH_JWT},
    {"PUT", API "/me/plan", h_me_plan, F_AUTH_JWT},
    {"GET", API "/me/tokens", h_tokens_list, F_AUTH_JWT},
    {"POST", API "/me/tokens", h_tokens_create, F_AUTH_JWT},
    {"DELETE", API "/me/tokens/:id", h_tokens_delete, F_AUTH_JWT},

    {"GET", API "/todos", h_todos_list, F_AUTH_ANY | F_VERIFIED},
    {"POST", API "/todos", h_todos_create, F_AUTH_ANY | F_VERIFIED},
    {"POST", API "/todos/clear-completed", h_todos_clear_completed, F_AUTH_ANY | F_VERIFIED},
    {"GET", API "/todos/:id", h_todos_get, F_AUTH_ANY | F_VERIFIED},
    {"PATCH", API "/todos/:id", h_todos_update, F_AUTH_ANY | F_VERIFIED},
    {"DELETE", API "/todos/:id", h_todos_delete, F_AUTH_ANY | F_VERIFIED},

    {"GET", API "/admin/users", h_admin_users, F_AUTH_JWT | F_ADMIN},
    {"DELETE", API "/admin/users/:id/sessions", h_admin_delete_user_sessions, F_AUTH_JWT | F_ADMIN},
    {"GET", API "/admin/sessions", h_admin_sessions, F_AUTH_JWT | F_ADMIN},
    {"DELETE", API "/admin/sessions/:id", h_admin_delete_session, F_AUTH_JWT | F_ADMIN},
};
#define ROUTE_COUNT ((int)(sizeof ROUTES / sizeof ROUTES[0]))

/* ------------------------------------------------------------------ responses */

void respond_json(ctx_t *ctx, int status, cJSON *body) {
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    http_response_set_body(ctx->res, status, "application/json", json);
}

static cJSON *error_body(const char *message) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "error", message);
    return o;
}

void respond_error(ctx_t *ctx, int status, const char *message) {
    respond_json(ctx, status, error_body(message));
}

void respond_error_code(ctx_t *ctx, int status, const char *code, const char *message) {
    cJSON *o = error_body(message);
    cJSON_AddStringToObject(o, "code", code);
    respond_json(ctx, status, o);
}

void respond_field_error(ctx_t *ctx, const char *field, const char *message) {
    cJSON *o = error_body("Invalid data.");
    cJSON *fields = cJSON_AddObjectToObject(o, "fields");
    cJSON *list = cJSON_AddArrayToObject(fields, field);
    cJSON_AddItemToArray(list, cJSON_CreateString(message));
    respond_json(ctx, 400, o);
}

void respond_no_content(ctx_t *ctx) {
    http_response_set_body(ctx->res, 204, NULL, NULL);
}

void respond_not_found(ctx_t *ctx) {
    respond_error(ctx, 404, "Not found.");
}

void respond_server_error(ctx_t *ctx) {
    respond_error(ctx, 500, "Internal server error.");
}

void respond_deleted(ctx_t *ctx, long long count) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "deleted", (double)count);
    respond_json(ctx, 200, o);
}

/* --------------------------------------------------------- request body/query */

cJSON *read_json_body(ctx_t *ctx, const char *const *allowed) {
    const char *body = ctx->req->body;
    if (!body || ctx->req->body_len == 0) return cJSON_CreateObject();

    const char *ct = http_header(ctx->req, "content-type");
    if (!ct || strncmp(ct, "application/json", 16) != 0) {
        respond_error(ctx, 415, "Content-Type must be application/json.");
        return NULL;
    }
    if (strlen(body) != ctx->req->body_len) {
        respond_error(ctx, 400, "Request body must be valid JSON.");
        return NULL;
    }
    cJSON *obj = cJSON_ParseWithOpts(body, NULL, true);
    if (!obj) {
        respond_error(ctx, 400, "Request body must be valid JSON.");
        return NULL;
    }
    if (!cJSON_IsObject(obj)) {
        cJSON_Delete(obj);
        respond_error(ctx, 400, "Request body must be a JSON object.");
        return NULL;
    }

    cJSON *unknown = NULL;
    const cJSON *item;
    cJSON_ArrayForEach(item, obj) {
        bool ok = false;
        for (int i = 0; allowed && allowed[i]; i++) {
            if (strcmp(item->string, allowed[i]) == 0) ok = true;
        }
        if (!ok) {
            if (!unknown) unknown = cJSON_CreateArray();
            cJSON_AddItemToArray(unknown, cJSON_CreateString(item->string));
        }
    }
    if (unknown) {
        cJSON_Delete(obj);
        cJSON *err = error_body("Unknown fields.");
        cJSON_AddItemToObject(err, "fields", unknown);
        respond_json(ctx, 400, err);
        return NULL;
    }
    return obj;
}

bool json_string_field(ctx_t *ctx, const cJSON *obj, const char *key, bool required, const char **out) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    *out = NULL;
    if (!item || cJSON_IsNull(item)) {
        if (required) {
            respond_field_error(ctx, key, "This field is required.");
            return false;
        }
        return true;
    }
    if (!cJSON_IsString(item) || !utf8_valid(item->valuestring)) {
        respond_field_error(ctx, key, "Must be a string.");
        return false;
    }
    *out = item->valuestring;
    return true;
}

static bool query_int(ctx_t *ctx, const char *name, int def, int min, int max, int *out) {
    const char *v = http_query(ctx->req, name);
    int64_t n = def;
    if (v && !parse_int64(v, &n)) {
        respond_error(ctx, 400, "limit and offset must be integers.");
        return false;
    }
    *out = (int)(n < min ? min : n > max ? max : n);
    return true;
}

bool query_paging(ctx_t *ctx, int *limit, int *offset) {
    return query_int(ctx, "limit", 50, 1, 100, limit) && query_int(ctx, "offset", 0, 0, 1000000000, offset);
}

bool path_id(ctx_t *ctx, const char *name, char out[24]) {
    int64_t id;
    if (!parse_int64(http_path_param(ctx->req, name), &id) || id <= 0) {
        respond_not_found(ctx);
        return false;
    }
    snprintf(out, 24, "%lld", (long long)id);
    return true;
}

char *like_pattern(const char *q) {
    buf_t b;
    buf_init(&b);
    buf_append_str(&b, "%");
    for (const char *p = q; *p; p++) {
        if (*p == '%' || *p == '_' || *p == '\\') buf_append_str(&b, "\\");
        buf_append(&b, p, 1);
    }
    buf_append_str(&b, "%");
    return buf_take(&b);
}

/* ---------------------------------------------------------------------- users */

static char *dup_or_empty(const char *s) {
    return xstrdup(s ? s : "");
}

bool user_from_row(const db_result_t *r, int row, user_t *out) {
    if (row >= db_rows(r)) return false;
    out->id = db_int(r, row, "id");
    out->email = dup_or_empty(db_str(r, row, "email"));
    out->full_name = dup_or_empty(db_str(r, row, "full_name"));
    out->email_verified = db_bool(r, row, "email_verified");
    out->plan = dup_or_empty(db_str(r, row, "plan"));
    out->is_admin = db_bool(r, row, "is_admin");
    out->is_active = db_bool(r, row, "is_active");
    out->created_at = dup_or_empty(db_str(r, row, "created_at"));
    return true;
}

void user_free(user_t *u) {
    free(u->email);
    free(u->full_name);
    free(u->plan);
    free(u->created_at);
    memset(u, 0, sizeof *u);
}

cJSON *user_to_json(const user_t *u) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", (double)u->id);
    cJSON_AddStringToObject(o, "email", u->email);
    cJSON_AddStringToObject(o, "full_name", u->full_name);
    cJSON_AddBoolToObject(o, "email_verified", u->email_verified);
    cJSON_AddStringToObject(o, "plan", u->plan);
    cJSON_AddBoolToObject(o, "is_admin", u->is_admin);
    cJSON_AddStringToObject(o, "created_at", u->created_at);
    return o;
}

bool user_load(db_conn_t *db, int64_t id, user_t *out) {
    char ids[24];
    snprintf(ids, sizeof ids, "%lld", (long long)id);
    const char *params[] = {ids};
    db_result_t *r = db_query(db, "SELECT " USER_COLUMNS " FROM users WHERE id = $1", 1, params);
    if (!r) return false;
    bool ok = user_from_row(r, 0, out);
    db_result_free(r);
    return ok;
}

/* ------------------------------------------------------------------- sessions */

#define SESSION_COOKIE "taskly_refresh"
#define SESSION_COOKIE_PATH API "/auth/refresh"
#define SESSION_COOKIE_MAX_AGE (365 * 24 * 3600)

void session_cookie_set(ctx_t *ctx, const char *refresh_token) {
    char *cookie = xasprintf(SESSION_COOKIE "=%s; Path=" SESSION_COOKIE_PATH "; Max-Age=%d; HttpOnly; SameSite=Strict%s",
                             refresh_token ? refresh_token : "", refresh_token ? SESSION_COOKIE_MAX_AGE : 0,
                             g_config.cookie_secure ? "; Secure" : "");
    http_response_add_header(ctx->res, "Set-Cookie", cookie);
    free(cookie);
}

char *session_cookie_value(const ctx_t *ctx) {
    const char *header = http_header(ctx->req, "cookie");
    if (!header) return NULL;
    const size_t name_len = strlen(SESSION_COOKIE);
    for (const char *p = header; *p;) {
        while (*p == ' ' || *p == ';') p++;
        size_t len = strcspn(p, ";");
        if (len > name_len && strncmp(p, SESSION_COOKIE, name_len) == 0 && p[name_len] == '=') {
            return len > name_len + 1 ? xstrndup(p + name_len + 1, len - name_len - 1) : NULL;
        }
        p += len;
    }
    return NULL;
}

void sessions_purge_expired(ctx_t *ctx, int64_t user_id) {
    char uid[24];
    snprintf(uid, sizeof uid, "%lld", (long long)user_id);
    const char *params[] = {uid};
    db_exec(ctx->db, "DELETE FROM sessions WHERE user_id = $1 AND NOT (" SESSION_ALIVE("") ")", 1, params);
}

cJSON *access_token_json(int64_t user_id, int64_t session_id) {
    int64_t now = now_unix();
    jwt_claims_t claims = {
        .user_id = user_id,
        .session_id = session_id,
        .issued_at = now,
        .expires_at = now + g_config.access_token_ttl,
    };
    char *access = jwt_sign(&claims, g_config.jwt_secret);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "access_token", access);
    cJSON_AddStringToObject(o, "token_type", "Bearer");
    cJSON_AddNumberToObject(o, "expires_in", g_config.access_token_ttl);
    cJSON_AddNumberToObject(o, "session_id", (double)session_id);
    free(access);
    return o;
}

cJSON *session_start(ctx_t *ctx, const user_t *user) {
    sessions_purge_expired(ctx, user->id);

    char *refresh = crypto_random_token("rt_", 32);
    char hash[65], uid[24];
    crypto_sha256_hex(refresh, hash);
    snprintf(uid, sizeof uid, "%lld", (long long)user->id);
    const char *ua = http_header(ctx->req, "user-agent");
    char ua_short[256];
    snprintf(ua_short, sizeof ua_short, "%s", ua && utf8_valid(ua) ? ua : "");
    const char *params[] = {uid, hash, ua_short, ctx->req->client_ip};
    db_result_t *r = db_query(ctx->db,
                           "INSERT INTO sessions (user_id, refresh_token_hash, user_agent, ip) "
                           "VALUES ($1, $2, $3, $4) RETURNING id",
                           4, params);
    if (!r) {
        free(refresh);
        return NULL;
    }
    int64_t session_id = db_int(r, 0, "id");
    db_result_free(r);

    session_cookie_set(ctx, refresh);
    free(refresh);
    cJSON *o = access_token_json(user->id, session_id);
    cJSON_AddItemToObject(o, "user", user_to_json(user));
    return o;
}

/* ------------------------------------------------------------- authentication */

/* Read-your-writes with replicas: after a user's write, their reads go to the primary
 * for READ_AFTER_WRITE_SECONDS. Users share slots by id modulo the table size; a
 * collision only sends another user's reads to the primary as well. */
#define WRITE_SLOTS 65536
static _Atomic int64_t last_write[WRITE_SLOTS];

static bool wrote_recently(int64_t user_id) {
    return now_unix() - atomic_load(&last_write[user_id % WRITE_SLOTS]) < g_config.read_after_write_secs;
}

static void note_write(int64_t user_id) {
    atomic_store(&last_write[user_id % WRITE_SLOTS], now_unix());
}

static bool auth_api_token(ctx_t *ctx, const char *raw) {
    char hash[65];
    crypto_sha256_hex(raw, hash);
    const char *params[] = {hash};
    db_result_t *r = db_query(ctx->db,
                           "SELECT user_id, (last_used_at IS NULL OR last_used_at < @AGO('60 seconds')) AS stale "
                           "FROM api_tokens WHERE key_hash = $1",
                           1, params);
    if (!r) return false;
    bool found = db_rows(r) == 1;
    int64_t uid = found ? db_int(r, 0, "user_id") : 0;
    bool stale = found && db_bool(r, 0, "stale");
    db_result_free(r);
    /* last_used_at is kept to the minute: one write per token per minute, not per request. */
    if (stale) db_exec(ctx->db, "UPDATE api_tokens SET last_used_at = @NOW WHERE key_hash = $1", 1, params);
    if (!found || !user_load(ctx->db, uid, &ctx->user)) return false;
    ctx->auth = AUTH_API_TOKEN;
    return true;
}

/* A valid JWT is not enough: its session must still exist (ending a session revokes its tokens). */
static bool auth_jwt(ctx_t *ctx, const char *raw) {
    jwt_claims_t claims;
    if (!jwt_verify(raw, g_config.jwt_secret, now_unix(), &claims)) return false;
    char uid[24], sid[24];
    snprintf(uid, sizeof uid, "%lld", (long long)claims.user_id);
    snprintf(sid, sizeof sid, "%lld", (long long)claims.session_id);
    const char *params[] = {sid, uid};
    db_result_t *r = db_query(ctx->db,
                           "SELECT 1 FROM sessions WHERE id = $1 AND user_id = $2 AND " SESSION_ALIVE(""),
                           2, params);
    if (!r) return false;
    bool alive = db_rows(r) == 1;
    db_result_free(r);
    if (!alive || !user_load(ctx->db, claims.user_id, &ctx->user)) return false;
    ctx->auth = AUTH_JWT;
    ctx->session_id = claims.session_id;
    return true;
}

static bool check_token(ctx_t *ctx, const char *token, int flags) {
    bool ok = false;
    if (token && *token) {
        bool is_api_token = strncmp(token, "tk_", 3) == 0;
        if (is_api_token && (flags & F_AUTH_ANY)) ok = auth_api_token(ctx, token);
        else if (!is_api_token) ok = auth_jwt(ctx, token);
    }
    if (ok && !ctx->user.is_active) {
        user_free(&ctx->user);
        ctx->auth = AUTH_NONE;
        ok = false;
    }
    return ok;
}

/* Returns false after responding with an error. */
static bool authenticate(ctx_t *ctx, int flags) {
    const char *header = http_header(ctx->req, "authorization");
    const char *token = NULL;
    if (header && strncasecmp(header, "Bearer ", 7) == 0) token = header + 7;
    while (token && *token == ' ') token++;

    /* Always on the primary: ending a session or deleting a token revokes it at once,
     * which a lagging replica can't promise. The request's other reads may use one. */
    bool reading = db_on_replica(ctx->db);
    db_prefer_replica(ctx->db, false);
    bool ok = check_token(ctx, token, flags);
    if (ok && reading && !wrote_recently(ctx->user.id)) db_prefer_replica(ctx->db, true);
    if (!ok) {
        http_response_add_header(ctx->res, "WWW-Authenticate", "Bearer");
        respond_error(ctx, 401, "Invalid or missing access token.");
        return false;
    }
    if ((flags & F_ADMIN) && !ctx->user.is_admin) {
        respond_error_code(ctx, 403, "admin_required", "Administrator access required.");
        return false;
    }
    if ((flags & F_VERIFIED) && !ctx->user.email_verified) {
        respond_error_code(ctx, 403, "email_not_verified", "Confirm your email address first.");
        return false;
    }
    return true;
}

/* -------------------------------------------------------------------- routing */

/* Match pattern against path, capturing ':name' segments into req->path_params. */
static bool match_route(const char *pattern, const char *path, http_request_t *req, bool capture) {
    const char *p = pattern, *s = path;
    int captured = 0;
    http_param_t params[HTTP_MAX_PATH_PARAMS];

    while (*p && *s) {
        if (*p != '/' || *s != '/') goto no_match;
        p++;
        s++;
        size_t plen = strcspn(p, "/");
        size_t slen = strcspn(s, "/");
        if (*p == ':') {
            if (slen == 0 || captured >= HTTP_MAX_PATH_PARAMS) goto no_match;
            params[captured].key = xstrndup(p + 1, plen - 1);
            params[captured].value = xstrndup(s, slen);
            captured++;
        } else if (plen != slen || strncmp(p, s, plen) != 0) {
            goto no_match;
        }
        p += plen;
        s += slen;
    }
    /* A trailing slash is ignored. */
    if (*s == '/' && s[1] == '\0') s++;
    if (*p || *s) goto no_match;

    for (int i = 0; i < captured; i++) {
        if (capture) {
            req->path_params[req->path_param_count++] = params[i];
        } else {
            free(params[i].key);
            free(params[i].value);
        }
    }
    return true;

no_match:
    for (int i = 0; i < captured; i++) {
        free(params[i].key);
        free(params[i].value);
    }
    return false;
}

static void apply_cors(ctx_t *ctx) {
    const char *allowed = g_config.cors_allow_origin;
    const char *origin = http_header(ctx->req, "origin");
    if (!allowed || !origin) return;
    if (strcmp(allowed, "*") != 0 && strcmp(allowed, origin) != 0) return;
    http_response_add_header(ctx->res, "Access-Control-Allow-Origin", strcmp(allowed, "*") == 0 ? "*" : origin);
    http_response_add_header(ctx->res, "Vary", "Origin");
    http_response_add_header(ctx->res, "Access-Control-Allow-Headers", "Authorization, Content-Type");
    http_response_add_header(ctx->res, "Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS");
    http_response_add_header(ctx->res, "Access-Control-Max-Age", "600");
}

/* Server-Timing: where this request spent its time (Chrome DevTools and k6 read it).
 * queue: the complete request waited this long for a worker (not part of total). */
static void add_server_timing(ctx_t *ctx, double started) {
    double total = now_monotonic_ms() - started;
    double app = total - g_timing.db_ms - g_timing.pool_ms - g_timing.hash_ms;
    char value[320];
    snprintf(value, sizeof value,
             "db;dur=%.3f;desc=\"%d queries\", pool;dur=%.3f, hash;dur=%.3f, app;dur=%.3f, total;dur=%.3f, "
             "queue;dur=%.3f",
             g_timing.db_ms, g_timing.db_queries, g_timing.pool_ms, g_timing.hash_ms, app < 0 ? 0 : app, total,
             ctx->req->queue_ms);
    http_response_add_header(ctx->res, "Server-Timing", value);
}

static void handle(ctx_t *ctx);

void app_handle(http_request_t *req, http_response_t *res) {
    ctx_t ctx = {.req = req, .res = res, .auth = AUTH_NONE};
    double started = now_monotonic_ms();
    memset(&g_timing, 0, sizeof g_timing);
    handle(&ctx);
    if (g_config.server_timing) add_server_timing(&ctx, started);
}

static void handle(ctx_t *ctx_ptr) {
    ctx_t ctx = *ctx_ptr;
    http_request_t *req = ctx.req;
    http_response_t *res = ctx.res;
    apply_cors(&ctx);

    const char *method = strcmp(req->method, "HEAD") == 0 ? "GET" : req->method;
    const route_t *route = NULL;
    char allow[128] = "";

    for (int i = 0; i < ROUTE_COUNT; i++) {
        if (!match_route(ROUTES[i].pattern, req->path, req, false)) continue;
        if (strcmp(ROUTES[i].method, method) == 0) {
            route = &ROUTES[i];
            match_route(route->pattern, req->path, req, true);
            break;
        }
        if (!strstr(allow, ROUTES[i].method)) {
            if (allow[0]) strncat(allow, ", ", sizeof allow - strlen(allow) - 1);
            strncat(allow, ROUTES[i].method, sizeof allow - strlen(allow) - 1);
        }
    }

    if (!route) {
        if (allow[0] && strcmp(req->method, "OPTIONS") == 0) {
            respond_no_content(&ctx);
        } else if (allow[0]) {
            http_response_add_header(res, "Allow", allow);
            respond_error(&ctx, 405, "Method not allowed.");
        } else {
            respond_not_found(&ctx);
        }
        return;
    }

    if (route->flags & F_RATE_LIMITED) {
        char key[128];
        snprintf(key, sizeof key, "auth|%s", req->client_ip);
        int retry_after = 0;
        if (!ratelimit_allow(key, g_config.auth_rate_limit, now_unix(), &retry_after)) {
            char ra[16];
            snprintf(ra, sizeof ra, "%d", retry_after);
            http_response_add_header(res, "Retry-After", ra);
            respond_error(&ctx, 429, "Too many requests, slow down.");
            return;
        }
    }

    ctx.db = db_acquire();
    bool reading = strcmp(req->method, "GET") == 0 || strcmp(req->method, "HEAD") == 0;
    db_prefer_replica(ctx.db, reading);
    if (!(route->flags & (F_AUTH_JWT | F_AUTH_ANY)) || authenticate(&ctx, route->flags)) {
        route->handler(&ctx);
        if (!reading && ctx.auth != AUTH_NONE) note_write(ctx.user.id);
    }
    db_release(ctx.db);
    if (ctx.auth != AUTH_NONE) user_free(&ctx.user);

    if (!res->body && res->status != 204) respond_server_error(&ctx);
}
