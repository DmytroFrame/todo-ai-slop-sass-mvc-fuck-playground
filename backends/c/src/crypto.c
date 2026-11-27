#include "crypto.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

#define PBKDF2_PREFIX "pbkdf2_sha256"
#define SALT_CHARS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"

void crypto_random(unsigned char *buf, size_t len) {
    if (RAND_bytes(buf, (int)len) != 1) {
        log_error("RAND_bytes failed");
        abort();
    }
}

char *crypto_random_token(const char *prefix, size_t nbytes) {
    unsigned char raw[64];
    if (nbytes > sizeof raw) nbytes = sizeof raw;
    crypto_random(raw, nbytes);
    char *body = base64url_encode(raw, nbytes);
    char *token = xasprintf("%s%s", prefix, body);
    free(body);
    return token;
}

void crypto_sha256_hex(const char *input, char out[65]) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256((const unsigned char *)input, strlen(input), digest);
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++) snprintf(out + i * 2, 3, "%02x", digest[i]);
    out[64] = '\0';
}

void crypto_hmac_sha256(const void *key, size_t key_len, const void *data, size_t data_len,
                        unsigned char out[32]) {
    unsigned int out_len = 32;
    HMAC(EVP_sha256(), key, (int)key_len, data, data_len, out, &out_len);
}

bool crypto_equal(const void *a, const void *b, size_t len) {
    return CRYPTO_memcmp(a, b, len) == 0;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *b64_encode(const unsigned char *data, size_t len, bool url) {
    size_t out_len = 4 * ((len + 2) / 3);
    char *out = xmalloc(out_len + 1);
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) v |= (uint32_t)data[i + 1] << 8;
        if (i + 2 < len) v |= data[i + 2];
        out[j++] = B64[(v >> 18) & 63];
        out[j++] = B64[(v >> 12) & 63];
        out[j++] = (i + 1 < len) ? B64[(v >> 6) & 63] : '=';
        out[j++] = (i + 2 < len) ? B64[v & 63] : '=';
    }
    out[j] = '\0';
    if (url) {
        for (size_t k = 0; k < j; k++) {
            if (out[k] == '+') out[k] = '-';
            else if (out[k] == '/') out[k] = '_';
        }
        while (j > 0 && out[j - 1] == '=') out[--j] = '\0';
    }
    return out;
}

char *base64_encode(const unsigned char *data, size_t len) {
    return b64_encode(data, len, false);
}

char *base64url_encode(const unsigned char *data, size_t len) {
    return b64_encode(data, len, true);
}

static int b64url_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-') return 62;
    if (c == '_') return 63;
    return -1;
}

unsigned char *base64url_decode(const char *s, size_t len, size_t *out_len) {
    if (len % 4 == 1) return NULL;
    unsigned char *out = xmalloc(len * 3 / 4 + 3);
    size_t j = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < len; i++) {
        int v = b64url_value(s[i]);
        if (v < 0) {
            free(out);
            return NULL;
        }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[j++] = (unsigned char)((acc >> bits) & 0xFF);
        }
    }
    *out_len = j;
    return out;
}

static bool pbkdf2(const char *password, const char *salt, int iterations, unsigned char out[32]) {
    return PKCS5_PBKDF2_HMAC(password, (int)strlen(password), (const unsigned char *)salt,
                             (int)strlen(salt), iterations, EVP_sha256(), 32, out) == 1;
}

char *password_hash(const char *password, int iterations) {
    unsigned char rnd[22];
    char salt[23];
    crypto_random(rnd, sizeof rnd);
    for (size_t i = 0; i < sizeof rnd; i++) salt[i] = SALT_CHARS[rnd[i] % 62];
    salt[22] = '\0';

    unsigned char dk[32];
    if (!pbkdf2(password, salt, iterations, dk)) return NULL;
    char *b64 = base64_encode(dk, sizeof dk);
    char *encoded = xasprintf(PBKDF2_PREFIX "$%d$%s$%s", iterations, salt, b64);
    free(b64);
    return encoded;
}

/* Split "algo$iter$salt$hash" in place. */
static bool parse_encoded(char *copy, int *iterations, char **salt, char **hash) {
    char *algo = strtok(copy, "$");
    char *iter = strtok(NULL, "$");
    *salt = strtok(NULL, "$");
    *hash = strtok(NULL, "$");
    int64_t n;
    if (!algo || !iter || !*salt || !*hash || strcmp(algo, PBKDF2_PREFIX) != 0) return false;
    if (!parse_int64(iter, &n) || n < 1 || n > 100000000) return false;
    *iterations = (int)n;
    return true;
}

bool password_verify(const char *password, const char *encoded) {
    if (!password || !encoded) return false;
    char *copy = xstrdup(encoded);
    int iterations;
    char *salt, *hash;
    bool ok = false;
    if (parse_encoded(copy, &iterations, &salt, &hash)) {
        unsigned char dk[32];
        if (pbkdf2(password, salt, iterations, dk)) {
            char *b64 = base64_encode(dk, sizeof dk);
            ok = strlen(b64) == strlen(hash) && crypto_equal(b64, hash, strlen(b64));
            free(b64);
        }
    }
    free(copy);
    return ok;
}

bool password_needs_rehash(const char *encoded, int iterations) {
    char *copy = xstrdup(encoded);
    int current;
    char *salt, *hash;
    bool needs = !parse_encoded(copy, &current, &salt, &hash) || current < iterations;
    free(copy);
    return needs;
}
