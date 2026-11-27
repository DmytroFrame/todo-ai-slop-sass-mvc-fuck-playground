#include "jwt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "crypto.h"
#include "util.h"

#define JWT_HEADER "{\"alg\":\"HS256\",\"typ\":\"JWT\"}"
#define JWT_TYPE "access"
#define MAX_TOKEN_LEN 4096

char *jwt_sign(const jwt_claims_t *claims, const char *secret) {
    char *header = base64url_encode((const unsigned char *)JWT_HEADER, strlen(JWT_HEADER));

    cJSON *payload = cJSON_CreateObject();
    char sub[32], sid[32];
    snprintf(sub, sizeof sub, "%lld", (long long)claims->user_id);
    snprintf(sid, sizeof sid, "%lld", (long long)claims->session_id);
    cJSON_AddStringToObject(payload, "sub", sub);
    cJSON_AddStringToObject(payload, "sid", sid);
    cJSON_AddNumberToObject(payload, "iat", (double)claims->issued_at);
    cJSON_AddNumberToObject(payload, "exp", (double)claims->expires_at);
    cJSON_AddStringToObject(payload, "typ", JWT_TYPE);
    char *json = cJSON_PrintUnformatted(payload);
    cJSON_Delete(payload);
    char *body = base64url_encode((const unsigned char *)json, strlen(json));
    free(json);

    char *signing_input = xasprintf("%s.%s", header, body);
    unsigned char mac[32];
    crypto_hmac_sha256(secret, strlen(secret), signing_input, strlen(signing_input), mac);
    char *sig = base64url_encode(mac, sizeof mac);
    char *token = xasprintf("%s.%s", signing_input, sig);

    free(header);
    free(body);
    free(signing_input);
    free(sig);
    return token;
}

static bool get_int(const cJSON *obj, const char *key, int64_t *out) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(item)) return false;
    *out = (int64_t)item->valuedouble;
    return true;
}

bool jwt_verify(const char *token, const char *secret, int64_t now, jwt_claims_t *out) {
    if (!token) return false;
    size_t len = strlen(token);
    if (len == 0 || len > MAX_TOKEN_LEN) return false;

    const char *dot1 = strchr(token, '.');
    if (!dot1) return false;
    const char *dot2 = strchr(dot1 + 1, '.');
    if (!dot2 || strchr(dot2 + 1, '.')) return false;

    /* Signature first: never parse attacker-controlled JSON before authenticating it. */
    size_t sig_len;
    unsigned char *sig = base64url_decode(dot2 + 1, strlen(dot2 + 1), &sig_len);
    if (!sig) return false;
    unsigned char mac[32];
    crypto_hmac_sha256(secret, strlen(secret), token, (size_t)(dot2 - token), mac);
    bool sig_ok = sig_len == sizeof mac && crypto_equal(sig, mac, sizeof mac);
    free(sig);
    if (!sig_ok) return false;

    /* Header must declare exactly HS256 (rejects alg=none and friends). */
    size_t hdr_len;
    unsigned char *hdr = base64url_decode(token, (size_t)(dot1 - token), &hdr_len);
    if (!hdr) return false;
    char *hdr_str = xstrndup((const char *)hdr, hdr_len);
    free(hdr);
    cJSON *header = cJSON_Parse(hdr_str);
    free(hdr_str);
    const cJSON *alg = cJSON_GetObjectItemCaseSensitive(header, "alg");
    bool alg_ok = cJSON_IsString(alg) && strcmp(alg->valuestring, "HS256") == 0;
    cJSON_Delete(header);
    if (!alg_ok) return false;

    size_t body_len;
    unsigned char *body = base64url_decode(dot1 + 1, (size_t)(dot2 - dot1 - 1), &body_len);
    if (!body) return false;
    char *body_str = xstrndup((const char *)body, body_len);
    free(body);
    cJSON *payload = cJSON_Parse(body_str);
    free(body_str);
    if (!payload) return false;

    bool ok = false;
    jwt_claims_t c = {0};
    const cJSON *sub = cJSON_GetObjectItemCaseSensitive(payload, "sub");
    const cJSON *sid = cJSON_GetObjectItemCaseSensitive(payload, "sid");
    const cJSON *typ = cJSON_GetObjectItemCaseSensitive(payload, "typ");
    if (cJSON_IsString(sub) && parse_int64(sub->valuestring, &c.user_id) &&
        cJSON_IsString(sid) && parse_int64(sid->valuestring, &c.session_id) &&
        cJSON_IsString(typ) && strcmp(typ->valuestring, JWT_TYPE) == 0 && get_int(payload, "iat", &c.issued_at) &&
        get_int(payload, "exp", &c.expires_at) && c.expires_at > now) {
        *out = c;
        ok = true;
    }
    cJSON_Delete(payload);
    return ok;
}
