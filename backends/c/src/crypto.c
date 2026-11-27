#include "crypto.h"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "db.h"
#include "util.h"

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

/* ---------------------------------------------------------------- passwords */

static bool pbkdf2(const char *password, const char *salt, int iterations, unsigned char out[32]) {
    return PKCS5_PBKDF2_HMAC(password, (int)strlen(password), (const unsigned char *)salt,
                             (int)strlen(salt), iterations, EVP_sha256(), 32, out) == 1;
}

/* Legacy Django format: pbkdf2_sha256$<iterations>$<salt>$<base64 hash>. */
static bool pbkdf2_verify(const char *password, const char *encoded) {
    char *copy = xstrdup(encoded);
    char *save = NULL;
    char *algo = strtok_r(copy, "$", &save);
    char *iter = strtok_r(NULL, "$", &save);
    char *salt = strtok_r(NULL, "$", &save);
    char *hash = strtok_r(NULL, "$", &save);
    int64_t n;
    bool ok = false;
    if (algo && iter && salt && hash && !strtok_r(NULL, "$", &save) && parse_int64(iter, &n) && n >= 1 &&
        n <= 100000000) {
        unsigned char dk[32];
        if (pbkdf2(password, salt, (int)n, dk)) {
            char *b64 = base64_encode(dk, sizeof dk);
            ok = strlen(b64) == strlen(hash) && crypto_equal(b64, hash, strlen(b64));
            free(b64);
        }
    }
    free(copy);
    return ok;
}

#define ARGON2_SALT_LEN 16
#define ARGON2_HASH_LEN 32

static bool argon2id_raw(const char *password, const unsigned char *salt, size_t salt_len,
                         const argon2_params_t *p, unsigned char *out, size_t out_len) {
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "ARGON2ID", NULL);
    if (!kdf) {
        log_error("OpenSSL has no ARGON2ID KDF (needs OpenSSL >= 3.2)");
        return false;
    }
    EVP_KDF_CTX *ctx = EVP_KDF_CTX_new(kdf);
    EVP_KDF_free(kdf);
    if (!ctx) return false;
    uint32_t iterations = p->iterations, memory = p->memory_kib, lanes = p->parallelism, threads = 1;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, (void *)password, strlen(password)),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, (void *)salt, salt_len),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &iterations),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_THREADS, &threads),
        OSSL_PARAM_construct_end(),
    };
    bool ok = EVP_KDF_derive(ctx, out, out_len, params) == 1;
    EVP_KDF_CTX_free(ctx);
    return ok;
}

/* PHC strings use standard base64 without padding. */
static char *b64_nopad(const unsigned char *data, size_t len) {
    char *s = base64_encode(data, len);
    size_t n = strlen(s);
    while (n > 0 && s[n - 1] == '=') s[--n] = '\0';
    return s;
}

static unsigned char *b64_nopad_decode(const char *s, size_t *out_len) {
    /* Map to the URL-safe alphabet and reuse that decoder. */
    char *copy = xstrdup(s);
    for (char *c = copy; *c; c++) {
        if (*c == '+') *c = '-';
        else if (*c == '/') *c = '_';
        else if (*c == '-' || *c == '_') *c = '!'; /* not in the standard alphabet: make it fail */
    }
    unsigned char *out = base64url_decode(copy, strlen(copy), out_len);
    free(copy);
    return out;
}

typedef struct {
    argon2_params_t params;
    unsigned char *salt, *hash;
    size_t salt_len, hash_len;
} phc_t;

/* Parse `$argon2id$v=19$m=M,t=T,p=P$salt$hash`. */
static bool phc_parse(const char *encoded, phc_t *out) {
    memset(out, 0, sizeof *out);
    if (strncmp(encoded, "$argon2id$v=19$", 15) != 0) return false;
    unsigned m, t, p;
    int consumed = 0;
    if (sscanf(encoded + 15, "m=%u,t=%u,p=%u$%n", &m, &t, &p, &consumed) != 3 || consumed == 0) return false;
    if (m < 8 || m > 4194304 || t < 1 || t > 100 || p < 1 || p > 64) return false;
    const char *rest = encoded + 15 + consumed;
    const char *dollar = strchr(rest, '$');
    if (!dollar || strchr(dollar + 1, '$')) return false;
    char *salt_b64 = xstrndup(rest, (size_t)(dollar - rest));
    out->salt = b64_nopad_decode(salt_b64, &out->salt_len);
    out->hash = b64_nopad_decode(dollar + 1, &out->hash_len);
    free(salt_b64);
    out->params = (argon2_params_t){m, t, p};
    bool ok = out->salt && out->hash && out->salt_len >= 8 && out->hash_len >= 16 && out->hash_len <= 64;
    if (!ok) {
        free(out->salt);
        free(out->hash);
    }
    return ok;
}

/* Each Argon2 computation allocates memory_kib; with one thread per connection an
 * unbounded number could run at once, so at most HASH_CONCURRENCY do. Waiting for a
 * slot counts as hashing time in Server-Timing. */
static struct {
    pthread_mutex_t mutex;
    pthread_cond_t freed;
    int busy;
} hash_slots = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0};

static void hash_slot_acquire(void) {
    pthread_mutex_lock(&hash_slots.mutex);
    int limit = g_config.hash_concurrency > 0 ? g_config.hash_concurrency : 1; /* 0: config not loaded (tests) */
    while (hash_slots.busy >= limit) pthread_cond_wait(&hash_slots.freed, &hash_slots.mutex);
    hash_slots.busy++;
    pthread_mutex_unlock(&hash_slots.mutex);
}

static void hash_slot_release(void) {
    pthread_mutex_lock(&hash_slots.mutex);
    hash_slots.busy--;
    pthread_cond_signal(&hash_slots.freed);
    pthread_mutex_unlock(&hash_slots.mutex);
}

char *password_hash(const char *password, const argon2_params_t *params) {
    unsigned char salt[ARGON2_SALT_LEN], hash[ARGON2_HASH_LEN];
    crypto_random(salt, sizeof salt);
    double started = now_monotonic_ms();
    hash_slot_acquire();
    bool derived = argon2id_raw(password, salt, sizeof salt, params, hash, sizeof hash);
    hash_slot_release();
    g_timing.hash_ms += now_monotonic_ms() - started;
    if (!derived) return NULL;
    char *salt_b64 = b64_nopad(salt, sizeof salt);
    char *hash_b64 = b64_nopad(hash, sizeof hash);
    char *encoded = xasprintf("$argon2id$v=19$m=%u,t=%u,p=%u$%s$%s", params->memory_kib, params->iterations,
                              params->parallelism, salt_b64, hash_b64);
    free(salt_b64);
    free(hash_b64);
    return encoded;
}

static bool password_verify_untimed(const char *password, const char *encoded);

bool password_verify(const char *password, const char *encoded) {
    double started = now_monotonic_ms();
    hash_slot_acquire();
    bool ok = password_verify_untimed(password, encoded);
    hash_slot_release();
    g_timing.hash_ms += now_monotonic_ms() - started;
    return ok;
}

static bool password_verify_untimed(const char *password, const char *encoded) {
    if (!password || !encoded) return false;
    if (strncmp(encoded, "pbkdf2_sha256$", 14) == 0) return pbkdf2_verify(password, encoded);
    phc_t phc;
    if (!phc_parse(encoded, &phc)) return false;
    unsigned char *derived = xmalloc(phc.hash_len);
    bool ok = argon2id_raw(password, phc.salt, phc.salt_len, &phc.params, derived, phc.hash_len) &&
              crypto_equal(derived, phc.hash, phc.hash_len);
    free(derived);
    free(phc.salt);
    free(phc.hash);
    return ok;
}

bool password_needs_rehash(const char *encoded, const argon2_params_t *params) {
    phc_t phc;
    if (!phc_parse(encoded, &phc)) return true;
    free(phc.salt);
    free(phc.hash);
    return phc.params.memory_kib != params->memory_kib || phc.params.iterations != params->iterations ||
           phc.params.parallelism != params->parallelism;
}
