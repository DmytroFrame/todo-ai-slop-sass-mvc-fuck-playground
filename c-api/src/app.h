#ifndef TASKLY_APP_H
#define TASKLY_APP_H

#include <libpq-fe.h>
#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "http.h"

typedef struct {
    int64_t id;
    char *email;
    char *full_name;
    bool email_verified;
    char *plan;
    bool is_active;
    int64_t token_version;
    char *created_at;
} user_t;

typedef enum { AUTH_NONE, AUTH_JWT, AUTH_API_TOKEN } auth_method_t;

typedef struct {
    http_request_t *req;
    http_response_t *res;
    PGconn *db;
    user_t user;               /* valid when auth != AUTH_NONE */
    auth_method_t auth;
} ctx_t;

/* Entry point called by the HTTP server for every request. */
void app_handle(http_request_t *req, http_response_t *res);

/* ---- responses ---- */
void respond_json(ctx_t *ctx, int status, cJSON *body);             /* takes ownership */
void respond_error(ctx_t *ctx, int status, const char *message);
void respond_error_code(ctx_t *ctx, int status, const char *code, const char *message);
void respond_field_error(ctx_t *ctx, const char *field, const char *message);
void respond_no_content(ctx_t *ctx);
void respond_server_error(ctx_t *ctx);

/* ---- request body ---- */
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

/* ---- users ---- */
#define USER_COLUMNS \
    "id, email, full_name, email_verified, plan, is_active, token_version, " \
    "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at"

bool user_from_row(const PGresult *r, int row, user_t *out);
void user_free(user_t *u);
cJSON *user_to_json(const user_t *u);
/* Load a user by id; false if missing. */
bool user_load(PGconn *db, int64_t id, user_t *out);

/*
 * Issue a JWT access token + refresh token pair as JSON; NULL on DB error.
 * In cookie mode the refresh token goes into an httpOnly cookie instead of the body.
 */
cJSON *session_issue(ctx_t *ctx, const user_t *user);

/* ---- browser sessions (cookie mode) ----
 * A client opts in with the header `X-Session-Mode: cookie`. Browsers can't send
 * that header cross-site without a CORS preflight, so it doubles as CSRF protection
 * on top of SameSite=Strict. Without the header the cookie is ignored.
 */
bool session_cookie_mode(const ctx_t *ctx);
void session_cookie_clear(ctx_t *ctx);
/*
 * Refresh token from the body or, in cookie mode, from the cookie.
 * Returns a malloc'd string, or NULL after responding with an error.
 */
char *refresh_token_from_request(ctx_t *ctx, const cJSON *body);

#endif
