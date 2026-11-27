#ifndef TASKLY_HANDLERS_H
#define TASKLY_HANDLERS_H

#include "app.h"

/* misc */
void h_healthz(ctx_t *ctx);
void h_plans(ctx_t *ctx);

/* auth (handlers_auth.c) */
void h_signup(ctx_t *ctx);
void h_login(ctx_t *ctx);
void h_refresh(ctx_t *ctx);
void h_logout(ctx_t *ctx);
void h_logout_all(ctx_t *ctx);
void h_verify_email(ctx_t *ctx);
void h_resend_verification(ctx_t *ctx);
void h_password_reset(ctx_t *ctx);
void h_password_reset_confirm(ctx_t *ctx);

/* account (handlers_account.c) */
void h_me(ctx_t *ctx);
void h_me_update(ctx_t *ctx);
void h_me_delete(ctx_t *ctx);
void h_me_password(ctx_t *ctx);
void h_me_plan(ctx_t *ctx);
void h_tokens_list(ctx_t *ctx);
void h_tokens_create(ctx_t *ctx);
void h_tokens_delete(ctx_t *ctx);

/* todos (handlers_todos.c) */
void h_todos_list(ctx_t *ctx);
void h_todos_create(ctx_t *ctx);
void h_todos_get(ctx_t *ctx);
void h_todos_update(ctx_t *ctx);
void h_todos_delete(ctx_t *ctx);
void h_todos_clear_completed(ctx_t *ctx);

/* Shared by auth handlers: create a one-time email token and return the raw value. */
char *email_token_create(ctx_t *ctx, int64_t user_id, const char *purpose, int ttl_seconds);
void send_verification_email(ctx_t *ctx, const user_t *user);

#endif
