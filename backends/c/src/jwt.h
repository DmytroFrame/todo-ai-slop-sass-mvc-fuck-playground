#ifndef TASKLY_JWT_H
#define TASKLY_JWT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int64_t user_id;     /* "sub" */
    int64_t session_id;  /* "sid" */
    int64_t issued_at;
    int64_t expires_at;
} jwt_claims_t;

/* Sign an HS256 access token. Caller frees. */
char *jwt_sign(const jwt_claims_t *claims, const char *secret);

/*
 * Verify signature, algorithm, token type and expiry.
 * Returns false for any malformed, tampered or expired token.
 */
bool jwt_verify(const char *token, const char *secret, int64_t now, jwt_claims_t *out);

#endif
