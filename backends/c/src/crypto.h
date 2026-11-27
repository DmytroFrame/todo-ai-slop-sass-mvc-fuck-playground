#ifndef TASKLY_CRYPTO_H
#define TASKLY_CRYPTO_H

#include <stdbool.h>
#include <stddef.h>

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

/*
 * Password hashing in Django's format:
 *   pbkdf2_sha256$<iterations>$<salt>$<base64 hash>
 */
char *password_hash(const char *password, int iterations);
bool password_verify(const char *password, const char *encoded);
/* True if the hash uses fewer iterations than configured and should be upgraded. */
bool password_needs_rehash(const char *encoded, int iterations);

#endif
