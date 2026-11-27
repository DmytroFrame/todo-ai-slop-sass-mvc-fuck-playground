#ifndef TASKLY_APP_H
#define TASKLY_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "db.h"
#include "http.h"

typedef struct {
    int64_t id;
    char *email;
    char *full_name;
    bool email_verified;
    char *plan;
    bool is_admin;
    bool is_active;
    char *created_at;
} user_t;

typedef enum { AUTH_NONE, AUTH_JWT, AUTH_API_TOKEN } auth_method_t;

typedef struct {
    http_request_t *req;
    http_response_t *res;
    db_conn_t *db;
    user_t user;               /* valid when auth != AUTH_NONE */
    auth_method_t auth;
    int64_t session_id;        /* the JWT's session (AUTH_JWT only) */
} ctx_t;

/* Entry point called by the HTTP server for every request. */
void app_handle(http_request_t *req, http_response_t *res);

/* ---- responses ---- */
void respond_json(ctx_t *ctx, int status, cJSON *body);             /* takes ownership */
void respond_error(ctx_t *ctx, int status, const char *message);
void respond_error_code(ctx_t *ctx, int status, const char *code, const char *message);
void respond_field_error(ctx_t *ctx, const char *field, const char *message);
void respond_no_content(ctx_t *ctx);
void respond_not_found(ctx_t *ctx);
void respond_server_error(ctx_t *ctx);
void respond_deleted(ctx_t *ctx, long long count);                  /* {"deleted": n} */

/* ---- request body & query ---- */
/*
 * Parse the body as a JSON object whose keys are all in `allowed`
 * (NULL-terminated). On failure responds with 400/415 and returns NULL.
 */
cJSON *read_json_body(ctx_t *ctx, const char *const *allowed);
/*
 * Fetch a string field. Returns false (and responds 400) if the field is
 * present but not a valid UTF-8 string. *out is NULL when the field is absent.
 */
bool json_string_field(ctx_t *ctx, const cJSON *obj, const char *key, bool required, const char **out);
/* limit (default 50, clamped 1..100) and offset; false after responding 400. */
bool query_paging(ctx_t *ctx, int *limit, int *offset);
/* Positive integer path parameter; false after responding 404. */
bool path_id(ctx_t *ctx, const char *name, char out[24]);
/* Escape LIKE metacharacters and wrap in %…%. Caller frees. */
char *like_pattern(const char *q);

/* ---- timestamps: every API timestamp is rendered by the database (see db.h markers) ---- */
#define SQL_TS(expr) "@TS(" expr ")"

/* ---- users ---- */
#define USER_COLUMNS \
    "id, email, full_name, email_verified, plan, is_admin, is_active, " SQL_TS("created_at") " AS created_at"

bool user_from_row(const db_result_t *r, int row, user_t *out);
void user_free(user_t *u);
cJSON *user_to_json(const user_t *u);
/* Load a user by id; false if missing. */
bool user_load(db_conn_t *db, int64_t id, user_t *out);

/* ---- sessions (spec/README.md §1) ---- */
/* SQL condition: the session row with table prefix `s` is still alive. */
#define SESSION_ALIVE(s) s "last_used_at > @AGO('365 days')"
/* SQL expression: when that session expires if unused. */
#define SESSION_EXPIRES(s) "@PLUS(" s "last_used_at, '365 days')"

/*
 * Create a session for `user` (login/signup): stores it, sets the refresh cookie
 * and returns {access_token, token_type, expires_in, session_id, user}; NULL on DB error.
 */
cJSON *session_start(ctx_t *ctx, const user_t *user);
/* {access_token, token_type, expires_in, session_id} for an existing session. */
cJSON *access_token_json(int64_t user_id, int64_t session_id);
/* Set the refresh cookie; a NULL value expires it. */
void session_cookie_set(ctx_t *ctx, const char *refresh_token);
/* The refresh cookie from the request, malloc'd, or NULL. */
char *session_cookie_value(const ctx_t *ctx);
/* Delete a user's sessions that have been idle for a year. */
void sessions_purge_expired(ctx_t *ctx, int64_t user_id);

#endif
