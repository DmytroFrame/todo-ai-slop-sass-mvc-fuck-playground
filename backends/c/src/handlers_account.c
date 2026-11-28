/*
 * Profile, password change, plan switching, API tokens and account deletion.
 * All endpoints require a JWT access token (personal API tokens can't manage the account).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "crypto.h"
#include "db.h"
#include "handlers.h"
#include "plans.h"
#include "util.h"
#include "validate.h"

static void user_id_str(const ctx_t *ctx, char out[24]) {
    snprintf(out, 24, "%lld", (long long)ctx->user.id);
}

static long long count_rows(ctx_t *ctx, const char *sql) {
    char uid[24];
    user_id_str(ctx, uid);
    const char *params[] = {uid};
    db_result_t *r = db_query(ctx->db, sql, 1, params);
    if (!r) return -1;
    long long n = db_int(r, 0, "n");
    db_result_free(r);
    return n;
}

/* Verify the current password of the authenticated user. */
static bool check_password(ctx_t *ctx, const char *password) {
    char uid[24];
    user_id_str(ctx, uid);
    const char *params[] = {uid};
    db_result_t *r = db_query(ctx->db, "SELECT password_hash FROM users WHERE id = $1", 1, params);
    if (!r) return false;
    db_park(ctx->db); /* no connection held while hashing */
    bool ok = db_rows(r) == 1 && password_verify(password, db_str(r, 0, "password_hash"));
    db_result_free(r);
    return ok;
}

void h_healthz(ctx_t *ctx) {
    db_result_t *r = db_query(ctx->db, "SELECT 1", 0, NULL);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "status", r ? "ok" : "degraded");
    cJSON_AddStringToObject(o, "database", r ? "ok" : "unavailable");
    if (r) db_result_free(r);
    respond_json(ctx, r ? 200 : 503, o);
}

void h_plans(ctx_t *ctx) {
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < PLAN_COUNT; i++) cJSON_AddItemToArray(arr, plan_to_json(&PLANS[i]));
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemToObject(o, "plans", arr);
    respond_json(ctx, 200, o);
}

static void respond_me(ctx_t *ctx, const user_t *user) {
    long long todos = count_rows(ctx, "SELECT count(*) AS n FROM todos WHERE owner_id = $1");
    long long tokens = count_rows(ctx, "SELECT count(*) AS n FROM api_tokens WHERE user_id = $1");
    long long sessions = count_rows(ctx, "SELECT count(*) AS n FROM sessions WHERE user_id = $1 AND " SESSION_ALIVE(""));
    if (todos < 0 || tokens < 0 || sessions < 0) {
        respond_server_error(ctx);
        return;
    }
    cJSON *o = user_to_json(user);
    cJSON_AddItemToObject(o, "subscription", plan_to_json(plan_get(user->plan)));
    cJSON *usage = cJSON_AddObjectToObject(o, "usage");
    cJSON_AddNumberToObject(usage, "todos", (double)todos);
    cJSON_AddNumberToObject(usage, "api_tokens", (double)tokens);
    cJSON_AddNumberToObject(usage, "sessions", (double)sessions);
    respond_json(ctx, 200, o);
}

/* GET /me */
void h_me(ctx_t *ctx) {
    respond_me(ctx, &ctx->user);
}

/* PATCH /me {full_name} */
void h_me_update(ctx_t *ctx) {
    static const char *const allowed[] = {"full_name", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *full_name;
    if (json_string_field(ctx, body, "full_name", false, &full_name)) {
        if (full_name && utf8_length(full_name) > 150) {
            respond_field_error(ctx, "full_name", "Ensure this field has at most 150 characters.");
        } else {
            user_t updated = {0};
            db_result_t *r = NULL;
            if (full_name) {
                char uid[24];
                user_id_str(ctx, uid);
                const char *params[] = {uid, full_name};
                r = db_query(ctx->db,
                             "UPDATE users SET full_name = $2 WHERE id = $1 RETURNING " USER_COLUMNS,
                             2, params);
            }
            if (!full_name) {
                respond_me(ctx, &ctx->user);
            } else if (r && user_from_row(r, 0, &updated)) {
                respond_me(ctx, &updated);
                user_free(&updated);
            } else {
                respond_server_error(ctx);
            }
            if (r) db_result_free(r);
        }
    }
    cJSON_Delete(body);
}

/*
 * POST /me/password {current_password, new_password, sign_out_other_sessions?}
 * The current session stays signed in; other sessions only end when asked.
 */
void h_me_password(ctx_t *ctx) {
    static const char *const allowed[] = {"current_password", "new_password", "sign_out_other_sessions", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *current, *new_password;
    if (!json_string_field(ctx, body, "current_password", true, &current) ||
        !json_string_field(ctx, body, "new_password", true, &new_password)) {
        cJSON_Delete(body);
        return;
    }
    const cJSON *sign_out = cJSON_GetObjectItemCaseSensitive(body, "sign_out_other_sessions");
    if (sign_out && !cJSON_IsBool(sign_out) && !cJSON_IsNull(sign_out)) {
        respond_field_error(ctx, "sign_out_other_sessions", "Must be a boolean.");
        cJSON_Delete(body);
        return;
    }

    const char *err;
    if (!check_password(ctx, current)) {
        respond_field_error(ctx, "current_password", "Incorrect password.");
    } else if ((err = validate_password(new_password, ctx->user.email))) {
        respond_field_error(ctx, "new_password", err);
    } else {
        char uid[24], sid[24];
        user_id_str(ctx, uid);
        snprintf(sid, sizeof sid, "%lld", (long long)ctx->session_id);
        db_park(ctx->db); /* no connection held while hashing */
        char *hash = password_hash(new_password, &g_config.argon2);
        const char *params[] = {uid, hash};
        const char *session_params[] = {uid, sid};
        db_result_t *r = NULL;
        bool ok = db_begin(ctx->db) &&
                  db_exec(ctx->db, "UPDATE users SET password_hash = $2 WHERE id = $1", 2, params);
        long long signed_out = 0;
        if (ok && cJSON_IsTrue(sign_out)) {
            r = db_query(ctx->db, "DELETE FROM sessions WHERE user_id = $1 AND id <> $2", 2, session_params);
            ok = r != NULL;
            if (r) signed_out = db_affected(r);
        }
        free(hash);
        if (ok && db_commit(ctx->db)) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "signed_out_sessions", (double)signed_out);
            respond_json(ctx, 200, o);
        } else {
            db_rollback(ctx->db);
            respond_server_error(ctx);
        }
        if (r) db_result_free(r);
    }
    cJSON_Delete(body);
}

/* DELETE /me {password} */
void h_me_delete(ctx_t *ctx) {
    static const char *const allowed[] = {"password", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *password;
    if (json_string_field(ctx, body, "password", true, &password)) {
        if (!check_password(ctx, password)) {
            respond_field_error(ctx, "password", "Incorrect password.");
        } else {
            char uid[24];
            user_id_str(ctx, uid);
            const char *params[] = {uid};
            if (db_exec(ctx->db, "DELETE FROM users WHERE id = $1", 1, params)) {
                session_cookie_set(ctx, NULL);
                respond_no_content(ctx);
            } else {
                respond_server_error(ctx);
            }
        }
    }
    cJSON_Delete(body);
}

/* PUT /me/plan {plan} — manual switch until a payment provider is wired in. */
void h_me_plan(ctx_t *ctx) {
    static const char *const allowed[] = {"plan", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *code;
    if (json_string_field(ctx, body, "plan", true, &code)) {
        if (!plan_find(code)) {
            respond_field_error(ctx, "plan", "Unknown plan.");
        } else {
            char uid[24];
            user_id_str(ctx, uid);
            const char *params[] = {uid, code};
            db_result_t *r = db_query(ctx->db,
                                   "UPDATE users SET plan = $2 WHERE id = $1 RETURNING " USER_COLUMNS,
                                   2, params);
            user_t updated = {0};
            if (r && user_from_row(r, 0, &updated)) {
                respond_me(ctx, &updated);
                user_free(&updated);
            } else {
                respond_server_error(ctx);
            }
            if (r) db_result_free(r);
        }
    }
    cJSON_Delete(body);
}

static cJSON *token_row_to_json(const db_result_t *r, int row) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", (double)db_int(r, row, "id"));
    cJSON_AddStringToObject(o, "name", db_str(r, row, "name"));
    cJSON_AddStringToObject(o, "prefix", db_str(r, row, "key_prefix"));
    cJSON_AddStringToObject(o, "created_at", db_str(r, row, "created_at"));
    const char *used = db_str(r, row, "last_used_at");
    if (used) cJSON_AddStringToObject(o, "last_used_at", used);
    else cJSON_AddNullToObject(o, "last_used_at");
    return o;
}

#define TOKEN_COLUMNS \
    "id, name, key_prefix, " SQL_TS("created_at") " AS created_at, " SQL_TS("last_used_at") " AS last_used_at"

/* GET /me/tokens */
void h_tokens_list(ctx_t *ctx) {
    char uid[24];
    user_id_str(ctx, uid);
    const char *params[] = {uid};
    db_result_t *r = db_query(ctx->db,
                           "SELECT " TOKEN_COLUMNS " FROM api_tokens WHERE user_id = $1 ORDER BY created_at DESC, id DESC",
                           1, params);
    if (!r) {
        respond_server_error(ctx);
        return;
    }
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < db_rows(r); i++) cJSON_AddItemToArray(arr, token_row_to_json(r, i));
    db_result_free(r);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemToObject(o, "results", arr);
    respond_json(ctx, 200, o);
}

/* POST /me/tokens {name}: the raw key is returned once and never stored. */
void h_tokens_create(ctx_t *ctx) {
    static const char *const allowed[] = {"name", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *name;
    if (!json_string_field(ctx, body, "name", true, &name)) {
        cJSON_Delete(body);
        return;
    }
    char *trimmed_copy = xstrdup(name);
    char *trimmed = str_trim(trimmed_copy);
    const plan_t *plan = plan_get(ctx->user.plan);

    if (!*trimmed || utf8_length(trimmed) > 100) {
        respond_field_error(ctx, "name", "Name must be 1-100 characters.");
    } else {
        char uid[24];
        user_id_str(ctx, uid);
        const char *lock_params[] = {uid};
        /* Lock the user row so concurrent requests can't exceed the plan limit. */
        bool locked = db_begin(ctx->db) &&
                      db_exec(ctx->db, "SELECT 1 FROM users WHERE id = $1 @FOR_UPDATE", 1, lock_params);
        long long count = locked ? count_rows(ctx, "SELECT count(*) AS n FROM api_tokens WHERE user_id = $1") : -1;
        if (count < 0) {
            respond_server_error(ctx);
        } else if (count >= plan->max_api_tokens) {
            char *msg = xasprintf("Your %s plan allows up to %d API token(s). Upgrade for more.",
                                  plan->name, plan->max_api_tokens);
            respond_error_code(ctx, 403, "plan_limit_reached", msg);
            free(msg);
        } else {
            char *raw = crypto_random_token("tk_", 32);
            char hash[65], prefix[11];
            crypto_sha256_hex(raw, hash);
            snprintf(prefix, sizeof prefix, "%.10s", raw);
            const char *params[] = {uid, trimmed, hash, prefix};
            db_result_t *r = db_query(ctx->db,
                                   "INSERT INTO api_tokens(user_id, name, key_hash, key_prefix) "
                                   "VALUES ($1, $2, $3, $4) RETURNING " TOKEN_COLUMNS,
                                   4, params);
            if (r && db_commit(ctx->db)) {
                cJSON *o = token_row_to_json(r, 0);
                cJSON_AddStringToObject(o, "key", raw);
                respond_json(ctx, 201, o);
            } else {
                respond_server_error(ctx);
            }
            if (r) db_result_free(r);
            free(raw);
        }
        if (db_in_transaction(ctx->db)) db_rollback(ctx->db);
    }
    free(trimmed_copy);
    cJSON_Delete(body);
}

/* DELETE /me/tokens/:id */
void h_tokens_delete(ctx_t *ctx) {
    char ids[24], uid[24];
    if (!path_id(ctx, "id", ids)) return;
    user_id_str(ctx, uid);
    const char *params[] = {ids, uid};
    db_result_t *r = db_query(ctx->db, "DELETE FROM api_tokens WHERE id = $1 AND user_id = $2", 2, params);
    if (!r) {
        respond_server_error(ctx);
        return;
    }
    bool deleted = db_affected(r) == 1;
    db_result_free(r);
    if (deleted) respond_no_content(ctx);
    else respond_not_found(ctx);
}
