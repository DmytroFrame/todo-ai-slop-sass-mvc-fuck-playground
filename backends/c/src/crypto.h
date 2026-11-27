#ifndef TASKLY_CRYPTO_H
#define TASKLY_CRYPTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Fill buf with cryptographically secure random bytes. Aborts on failure. */
void crypto_random(unsigned char *buf, size_t len);

/* Random URL-safe token: prefix + base64url(nbytes random). Caller frees. */
char *crypto_random_token(const char *prefix, size_t nbytes);

/* Lowercase hex SHA-256 of a NUL-terminated string. out must hold 65 bytes. */
void crypto_sha256_hex(const char *input, char out[65]);

/* HMAC-SHA256; out must hold 32 bytes. */
void crypto_hmac_sha256(const void *key, size_t key_len, const void *data, size_t data_len,
                        unsigned char out[32]);

/* Constant-time comparison. */
bool crypto_equal(const void *a, const void *b, size_t len);

/* Base64 (standard, padded) and base64url (unpadded). Caller frees. */
char *base64_encode(const unsigned char *data, size_t len);
char *base64url_encode(const unsigned char *data, size_t len);
/* Returns malloc'd bytes and sets *out_len, or NULL on invalid input. */
unsigned char *base64url_decode(const char *s, size_t len, size_t *out_len);

/* Argon2id cost (spec/README.md §2). */
typedef struct {
    uint32_t memory_kib;
    uint32_t iterations;
    uint32_t parallelism;
} argon2_params_t;

/* New hash: Argon2id PHC string `$argon2id$v=19$m=…,t=…,p=…$salt$hash`. Caller frees; NULL on failure. */
char *password_hash(const char *password, const argon2_params_t *params);
/* Verifies Argon2id PHC strings and legacy Django `pbkdf2_sha256$…` hashes. */
bool password_verify(const char *password, const char *encoded);
/* True for PBKDF2 hashes and Argon2id hashes with other parameters. */
bool password_needs_rehash(const char *encoded, const argon2_params_t *params);

#endif
