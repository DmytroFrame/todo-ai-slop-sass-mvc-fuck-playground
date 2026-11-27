/*
 * Signup, login, session refresh, email verification and password reset.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "crypto.h"
#include "db.h"
#include "handlers.h"
#include "mailer.h"
#include "util.h"
#include "validate.h"

#define VERIFY_TTL (3 * 24 * 3600)
#define RESET_TTL (60 * 60)
#define EMAIL_COOLDOWN 60

static const char *PURPOSE_VERIFY = "verify_email";
static const char *PURPOSE_RESET = "password_reset";

/* A valid hash for a throwaway password, used to keep login timing uniform. */
static char *dummy_hash_value;
static pthread_once_t dummy_hash_once = PTHREAD_ONCE_INIT;

static void dummy_hash_init(void) {
    dummy_hash_value = password_hash("not-a-real-password", &g_config.argon2);
}

static const char *dummy_hash(void) {
    pthread_once(&dummy_hash_once, dummy_hash_init);
    return dummy_hash_value;
}

static char *email_token_create(ctx_t *ctx, int64_t user_id, const char *purpose, int ttl_seconds) {
    char *raw = crypto_random_token("", 32);
    char hash[65], uid[24], ttl[24];
    crypto_sha256_hex(raw, hash);
    snprintf(uid, sizeof uid, "%lld", (long long)user_id);
    snprintf(ttl, sizeof ttl, "%d", ttl_seconds);
    const char *params[] = {uid, purpose, hash, ttl};
    if (!db_exec(ctx->db,
                 "INSERT INTO email_tokens (user_id, purpose, token_hash, expires_at) "
                 "VALUES ($1, $2, $3, now() + make_interval(secs => $4::int))",
                 4, params)) {
        free(raw);
        return NULL;
    }
    return raw;
}

/* Seconds until another email of this purpose may be sent (0 = allowed now). */
static int email_cooldown_left(ctx_t *ctx, int64_t user_id, const char *purpose) {
    char uid[24], cd[16];
    snprintf(uid, sizeof uid, "%lld", (long long)user_id);
    snprintf(cd, sizeof cd, "%d", EMAIL_COOLDOWN);
    const char *params[] = {uid, purpose, cd};
    PGresult *r = db_query(ctx->db,
                           "SELECT CEIL(EXTRACT(EPOCH FROM (MAX(created_at) + make_interval(secs => $3::int) - now())))::int AS left "
                           "FROM email_tokens WHERE user_id = $1 AND purpose = $2",
                           3, params);
    if (!r) return 0;
    long long left = db_int(r, 0, "left");
    PQclear(r);
    return left > 0 ? (int)left : 0;
}

static void send_verification_email(ctx_t *ctx, const user_t *user) {
    char *token = email_token_create(ctx, user->id, PURPOSE_VERIFY, VERIFY_TTL);
    if (!token) return;
    char *subject = xasprintf("Confirm your email for %s", g_config.site_name);
    char *body = xasprintf(
        "Hi,\r\n\r\nThanks for signing up for %s! Please confirm your email address:\r\n\r\n"
        "%s/verify-email?token=%s\r\n\r\n"
        "If you didn't create an account, you can ignore this email.\r\n\r\n— The %s team",
        g_config.site_name, g_config.app_url, token, g_config.site_name);
    mailer_send(user->email, subject, body);
    free(subject);
    free(body);
    free(token);
}

/* Look up a user by (normalized) email. */
static bool user_by_email(ctx_t *ctx, const char *email, user_t *out, char **password_hash_out) {
    const char *params[] = {email};
    PGresult *r = db_query(ctx->db, "SELECT " USER_COLUMNS ", password_hash FROM users WHERE email = $1", 1, params);
    if (!r) return false;
    bool ok = user_from_row(r, 0, out);
    if (ok && password_hash_out) *password_hash_out = xstrdup(db_str(r, 0, "password_hash"));
    PQclear(r);
    return ok;
}

/* POST /auth/signup {email, password, full_name?} */
void h_signup(ctx_t *ctx) {
    static const char *const allowed[] = {"email", "password", "full_name", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *email_in, *password, *full_name;
    if (!json_string_field(ctx, body, "email", true, &email_in) ||
        !json_string_field(ctx, body, "password", true, &password) ||
        !json_string_field(ctx, body, "full_name", false, &full_name)) {
        cJSON_Delete(body);
        return;
    }

    char *email = xstrdup(email_in);
    char *trimmed = str_trim(email);
    const char *err = validate_email(trimmed);
    if (err) {
        respond_field_error(ctx, "email", err);
    } else if ((err = validate_password(password, trimmed))) {
        respond_field_error(ctx, "password", err);
    } else if (full_name && utf8_length(full_name) > 150) {
        respond_field_error(ctx, "full_name", "Ensure this field has at most 150 characters.");
    } else {
        char *hash = password_hash(password, &g_config.argon2);
        const char *params[] = {trimmed, hash, full_name ? full_name : ""};
        PGresult *r = db_query(ctx->db,
                               "INSERT INTO users (email, password_hash, full_name) VALUES ($1, $2, $3) "
                               "RETURNING " USER_COLUMNS,
                               3, params);
        free(hash);
        user_t user = {0};
        if (!r) {
            if (strcmp(db_last_sqlstate(ctx->db), "23505") == 0) {
                respond_field_error(ctx, "email", "An account with this email already exists.");
                ctx->res->status = 409;
            } else {
                respond_server_error(ctx);
            }
        } else {
            user_from_row(r, 0, &user);
            PQclear(r);
            send_verification_email(ctx, &user);
            cJSON *session = session_start(ctx, &user);
            if (session) respond_json(ctx, 201, session);
            else respond_server_error(ctx);
            user_free(&user);
        }
    }
    free(email);
    cJSON_Delete(body);
}

/* POST /auth/login {email, password} */
void h_login(ctx_t *ctx) {
    static const char *const allowed[] = {"email", "password", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *email_in, *password;
    if (!json_string_field(ctx, body, "email", true, &email_in) ||
        !json_string_field(ctx, body, "password", true, &password)) {
        cJSON_Delete(body);
        return;
    }

    char *email = xstrdup(email_in);
    char *trimmed = str_trim(email);
    str_tolower(trimmed);
    user_t user = {0};
    char *stored = NULL;
    bool found = user_by_email(ctx, trimmed, &user, &stored);
    /* Always hash so the response time doesn't reveal whether the email exists. */
    bool ok = password_verify(password, found ? stored : dummy_hash()) && found && user.is_active;

    if (!ok) {
        respond_error(ctx, 401, "Invalid email or password.");
    } else {
        char uid[24];
        snprintf(uid, sizeof uid, "%lld", (long long)user.id);
        if (password_needs_rehash(stored, &g_config.argon2)) {
            char *rehash = password_hash(password, &g_config.argon2);
            const char *params[] = {uid, rehash};
            db_exec(ctx->db, "UPDATE users SET password_hash = $2 WHERE id = $1", 2, params);
            free(rehash);
        }
        const char *params[] = {uid};
        db_exec(ctx->db, "UPDATE users SET last_login_at = now() WHERE id = $1", 1, params);
        cJSON *session = session_start(ctx, &user);
        if (session) respond_json(ctx, 200, session);
        else respond_server_error(ctx);
    }
    if (found) user_free(&user);
    free(stored);
    free(email);
    cJSON_Delete(body);
}

static void refresh_rejected(ctx_t *ctx) {
    session_cookie_set(ctx, NULL); /* make the browser drop a dead cookie */
    respond_error(ctx, 401, "Invalid or expired session.");
}

/*
 * POST /auth/refresh (cookie only): rotate the session's refresh token.
 * Presenting the previous token again means it was copied: the session ends.
 */
void h_refresh(ctx_t *ctx) {
    const char *csrf = http_header(ctx->req, "x-requested-with");
    if (!csrf || !*csrf) {
        respond_error_code(ctx, 403, "csrf_check_failed", "Missing X-Requested-With header.");
        return;
    }
    static const char *const allowed[] = {NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    cJSON_Delete(body);

    char *token = session_cookie_value(ctx);
    if (!token) {
        refresh_rejected(ctx);
        return;
    }
    char hash[65];
    crypto_sha256_hex(token, hash);
    free(token);

    if (!db_begin(ctx->db)) {
        respond_server_error(ctx);
        return;
    }
    const char *params[] = {hash};
    PGresult *r = db_query(ctx->db,
                           "SELECT s.id, s.user_id, " SESSION_ALIVE("s.") " AS alive, u.is_active "
                           "FROM sessions s JOIN users u ON u.id = s.user_id "
                           "WHERE s.refresh_token_hash = $1 FOR UPDATE OF s",
                           1, params);
    if (!r) {
        db_rollback(ctx->db);
        respond_server_error(ctx);
        return;
    }

    if (PQntuples(r) == 0) {
        PQclear(r);
        /* Not the current token. If it's the previous one, the token was copied. */
        PGresult *reuse = db_query(ctx->db,
                                   "DELETE FROM sessions WHERE previous_refresh_token_hash = $1 RETURNING id, user_id",
                                   1, params);
        if (reuse && PQntuples(reuse) > 0) {
            log_info("refresh token replay for user %s: ended session %s",
                     db_str(reuse, 0, "user_id"), db_str(reuse, 0, "id"));
        }
        if (reuse) PQclear(reuse);
        db_commit(ctx->db);
        refresh_rejected(ctx);
        return;
    }

    int64_t session_id = db_int(r, 0, "id");
    int64_t user_id = db_int(r, 0, "user_id");
    bool alive = db_bool(r, 0, "alive") && db_bool(r, 0, "is_active");
    char sid[24];
    snprintf(sid, sizeof sid, "%lld", (long long)session_id);
    PQclear(r);

    if (!alive) {
        const char *del[] = {sid};
        db_exec(ctx->db, "DELETE FROM sessions WHERE id = $1", 1, del);
        db_commit(ctx->db);
        refresh_rejected(ctx);
        return;
    }

    char *fresh = crypto_random_token("rt_", 32);
    char fresh_hash[65];
    crypto_sha256_hex(fresh, fresh_hash);
    const char *ua = http_header(ctx->req, "user-agent");
    char ua_short[256];
    snprintf(ua_short, sizeof ua_short, "%s", ua && utf8_valid(ua) ? ua : "");
    const char *update[] = {sid, fresh_hash, ua_short, ctx->req->client_ip};
    bool ok = db_exec(ctx->db,
                      "UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, "
                      "refresh_token_hash = $2, last_used_at = now(), user_agent = $3, ip = $4 WHERE id = $1",
                      4, update) &&
              db_commit(ctx->db);
    if (ok) {
        session_cookie_set(ctx, fresh);
        respond_json(ctx, 200, access_token_json(user_id, session_id));
    } else {
        db_rollback(ctx->db);
        respond_server_error(ctx);
    }
    free(fresh);
}

/*
 * Consume a one-time email token inside the current transaction.
 * Returns the user id, 0 if invalid/expired/used, -1 on DB error.
 */
static int64_t email_token_consume(ctx_t *ctx, const char *raw, const char *purpose) {
    char hash[65];
    crypto_sha256_hex(raw, hash);
    const char *params[] = {hash, purpose};
    PGresult *r = db_query(ctx->db,
                           "UPDATE email_tokens SET used_at = now() "
                           "WHERE token_hash = $1 AND purpose = $2 AND used_at IS NULL AND expires_at > now() "
                           "RETURNING user_id",
                           2, params);
    if (!r) return -1;
    int64_t uid = PQntuples(r) == 1 ? db_int(r, 0, "user_id") : 0;
    PQclear(r);
    return uid;
}

/* POST /auth/verify-email {token} */
void h_verify_email(ctx_t *ctx) {
    static const char *const allowed[] = {"token", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *token;
    if (!json_string_field(ctx, body, "token", true, &token)) {
        cJSON_Delete(body);
        return;
    }
    int64_t uid = email_token_consume(ctx, token, PURPOSE_VERIFY);
    cJSON_Delete(body);
    if (uid < 0) {
        respond_server_error(ctx);
        return;
    }
    if (uid == 0) {
        respond_error_code(ctx, 400, "invalid_token", "This link is invalid or has expired.");
        return;
    }
    char ids[24];
    snprintf(ids, sizeof ids, "%lld", (long long)uid);
    const char *params[] = {ids};
    PGresult *r = db_query(ctx->db, "UPDATE users SET email_verified = TRUE WHERE id = $1 RETURNING " USER_COLUMNS,
                           1, params);
    user_t user = {0};
    if (r && user_from_row(r, 0, &user)) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddItemToObject(o, "user", user_to_json(&user));
        respond_json(ctx, 200, o);
        user_free(&user);
    } else {
        respond_server_error(ctx);
    }
    if (r) PQclear(r);
}

/* POST /auth/resend-verification */
void h_resend_verification(ctx_t *ctx) {
    if (ctx->user.email_verified) {
        respond_error_code(ctx, 400, "already_verified", "Your email is already confirmed.");
        return;
    }
    int left = email_cooldown_left(ctx, ctx->user.id, PURPOSE_VERIFY);
    if (left > 0) {
        char ra[16];
        snprintf(ra, sizeof ra, "%d", left);
        http_response_add_header(ctx->res, "Retry-After", ra);
        respond_error(ctx, 429, "Please wait before requesting another email.");
        return;
    }
    send_verification_email(ctx, &ctx->user);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "detail", "Verification email sent.");
    respond_json(ctx, 202, o);
}

/* POST /auth/password-reset {email}: always 202, never reveals whether the account exists. */
void h_password_reset(ctx_t *ctx) {
    static const char *const allowed[] = {"email", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *email_in;
    if (!json_string_field(ctx, body, "email", true, &email_in)) {
        cJSON_Delete(body);
        return;
    }
    char *email = xstrdup(email_in);
    char *trimmed = str_trim(email);
    str_tolower(trimmed);

    user_t user = {0};
    if (user_by_email(ctx, trimmed, &user, NULL)) {
        if (user.is_active && email_cooldown_left(ctx, user.id, PURPOSE_RESET) == 0) {
            char *token = email_token_create(ctx, user.id, PURPOSE_RESET, RESET_TTL);
            if (token) {
                char *subject = xasprintf("Reset your %s password", g_config.site_name);
                char *text = xasprintf(
                    "Hi,\r\n\r\nSomeone requested a password reset for your %s account.\r\n"
                    "To choose a new password, open this link (valid for 1 hour):\r\n\r\n"
                    "%s/reset-password?token=%s\r\n\r\n"
                    "If it wasn't you, just ignore this email.\r\n\r\n— The %s team",
                    g_config.site_name, g_config.app_url, token, g_config.site_name);
                mailer_send(user.email, subject, text);
                free(subject);
                free(text);
                free(token);
            }
        }
        user_free(&user);
    }
    free(email);
    cJSON_Delete(body);

    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "detail", "If an account exists for that email, a reset link is on its way.");
    respond_json(ctx, 202, o);
}

/*
 * POST /auth/password-reset/confirm {token, new_password}
 * Ends every session: whoever knew the old password may be signed in somewhere.
 */
void h_password_reset_confirm(ctx_t *ctx) {
    static const char *const allowed[] = {"token", "new_password", NULL};
    cJSON *body = read_json_body(ctx, allowed);
    if (!body) return;
    const char *token, *new_password;
    if (!json_string_field(ctx, body, "token", true, &token) ||
        !json_string_field(ctx, body, "new_password", true, &new_password)) {
        cJSON_Delete(body);
        return;
    }

    /* One transaction: an invalid new password rolls back the token consumption. */
    if (!db_begin(ctx->db)) {
        respond_server_error(ctx);
        cJSON_Delete(body);
        return;
    }
    int64_t uid = email_token_consume(ctx, token, PURPOSE_RESET);
    user_t user = {0};
    if (uid < 0) {
        respond_server_error(ctx);
    } else if (uid == 0 || !user_load(ctx->db, uid, &user)) {
        respond_error_code(ctx, 400, "invalid_token", "This link is invalid or has expired.");
    } else {
        const char *err = validate_password(new_password, user.email);
        if (err) {
            respond_field_error(ctx, "new_password", err);
        } else {
            char ids[24];
            snprintf(ids, sizeof ids, "%lld", (long long)uid);
            char *hash = password_hash(new_password, &g_config.argon2);
            const char *params[] = {ids, hash};
            /* The reset link proves mailbox ownership, so the email counts as verified. */
            bool ok = db_exec(ctx->db, "UPDATE users SET password_hash = $2, email_verified = TRUE WHERE id = $1",
                              2, params) &&
                      db_exec(ctx->db,
                              "UPDATE email_tokens SET used_at = now() "
                              "WHERE user_id = $1 AND purpose = 'password_reset' AND used_at IS NULL",
                              1, params) &&
                      db_exec(ctx->db, "DELETE FROM sessions WHERE user_id = $1", 1, params) &&
                      db_commit(ctx->db);
            free(hash);
            if (ok) {
                session_cookie_set(ctx, NULL);
                respond_no_content(ctx);
            } else {
                respond_server_error(ctx);
            }
        }
        user_free(&user);
    }
    if (PQtransactionStatus(ctx->db) != PQTRANS_IDLE) db_rollback(ctx->db);
    cJSON_Delete(body);
}
