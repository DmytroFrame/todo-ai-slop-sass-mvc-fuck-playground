#include "http.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

static const char *find_crlfcrlf(const char *data, size_t len) {
    for (size_t i = 0; i + 3 < len; i++) {
        if (data[i] == '\r' && data[i + 1] == '\n' && data[i + 2] == '\r' && data[i + 3] == '\n') {
            return data + i;
        }
    }
    return NULL;
}

/* Find "\r\n" in [p, limit); never reads past limit. */
static const char *find_crlf(const char *p, const char *limit) {
    for (; p + 1 < limit; p++) {
        if (p[0] == '\r' && p[1] == '\n') return p;
    }
    return NULL;
}

static bool is_token_char(char c) {
    /* RFC 9110 tchar */
    return isalnum((unsigned char)c) || strchr("!#$%&'*+-.^_`|~", c) != NULL;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool http_url_decode(char *s, bool plus_as_space) {
    char *out = s;
    for (char *in = s; *in; in++) {
        if (*in == '%') {
            int hi = hexval(in[1]);
            int lo = hi >= 0 ? hexval(in[2]) : -1;
            if (hi < 0 || lo < 0) return false;
            char c = (char)(hi * 16 + lo);
            if (c == '\0') return false;
            *out++ = c;
            in += 2;
        } else if (plus_as_space && *in == '+') {
            *out++ = ' ';
        } else {
            *out++ = *in;
        }
    }
    *out = '\0';
    return true;
}

static bool parse_query(http_request_t *req) {
    if (!req->query || !*req->query) return true;
    char *copy = xstrdup(req->query);
    char *save = NULL;
    bool ok = true;
    for (char *pair = strtok_r(copy, "&", &save); pair; pair = strtok_r(NULL, "&", &save)) {
        if (!*pair) continue;
        if (req->query_count >= HTTP_MAX_QUERY_PARAMS) {
            ok = false;
            break;
        }
        char *eq = strchr(pair, '=');
        char *key = eq ? xstrndup(pair, (size_t)(eq - pair)) : xstrdup(pair);
        char *value = xstrdup(eq ? eq + 1 : "");
        http_param_t *p = &req->query_params[req->query_count++];
        p->key = key;
        p->value = value;
        if (!http_url_decode(key, true) || !http_url_decode(value, true)) {
            ok = false;
            break;
        }
    }
    free(copy);
    return ok;
}

http_parse_result_t http_parse_head(const char *data, size_t len, size_t max_body,
                                    http_request_t *req, size_t *header_bytes) {
    memset(req, 0, sizeof *req);
    const char *end = find_crlfcrlf(data, len);
    if (!end) return len >= HTTP_MAX_HEADER_BYTES ? HTTP_PARSE_HEADERS_TOO_LARGE : HTTP_PARSE_INCOMPLETE;
    if ((size_t)(end - data) + 4 > HTTP_MAX_HEADER_BYTES) return HTTP_PARSE_HEADERS_TOO_LARGE;
    *header_bytes = (size_t)(end - data) + 4;

    /* Request line: METHOD SP target SP HTTP/1.x */
    const char *block_end = end + 4;
    const char *line_end = find_crlf(data, block_end);
    if (!line_end || line_end > end) return HTTP_PARSE_BAD_REQUEST;
    const char *sp1 = memchr(data, ' ', (size_t)(line_end - data));
    if (!sp1 || sp1 == data) return HTTP_PARSE_BAD_REQUEST;
    const char *sp2 = memchr(sp1 + 1, ' ', (size_t)(line_end - sp1 - 1));
    if (!sp2 || sp2 == sp1 + 1) return HTTP_PARSE_BAD_REQUEST;

    for (const char *p = data; p < sp1; p++) {
        if (!is_token_char(*p)) return HTTP_PARSE_BAD_REQUEST;
    }
    size_t vlen = (size_t)(line_end - sp2 - 1);
    if (vlen != 8 || strncmp(sp2 + 1, "HTTP/1.", 7) != 0 || (sp2[8] != '0' && sp2[8] != '1')) {
        return HTTP_PARSE_BAD_REQUEST;
    }
    req->version_minor = sp2[8] - '0';
    req->method = xstrndup(data, (size_t)(sp1 - data));

    char *target = xstrndup(sp1 + 1, (size_t)(sp2 - sp1 - 1));
    if (target[0] != '/') {
        free(target);
        return HTTP_PARSE_BAD_REQUEST;
    }
    for (char *p = target; *p; p++) {
        if ((unsigned char)*p <= 0x20 || *p == 0x7f) {
            free(target);
            return HTTP_PARSE_BAD_REQUEST;
        }
    }
    char *q = strchr(target, '?');
    if (q) {
        req->query = xstrdup(q + 1);
        *q = '\0';
    }
    req->path = target;
    if (!http_url_decode(req->path, false) || !parse_query(req)) return HTTP_PARSE_BAD_REQUEST;

    /* Headers */
    const char *p = line_end + 2;
    bool has_content_length = false;
    while (p < end + 2) {
        const char *eol = find_crlf(p, block_end);
        if (!eol) return HTTP_PARSE_BAD_REQUEST;
        if (eol == p) break;
        const char *colon = memchr(p, ':', (size_t)(eol - p));
        if (!colon || colon == p) return HTTP_PARSE_BAD_REQUEST;
        for (const char *c = p; c < colon; c++) {
            if (!is_token_char(*c)) return HTTP_PARSE_BAD_REQUEST;
        }
        if (req->header_count >= HTTP_MAX_HEADERS) return HTTP_PARSE_HEADERS_TOO_LARGE;

        char *name = xstrndup(p, (size_t)(colon - p));
        str_tolower(name);
        char *raw_value = xstrndup(colon + 1, (size_t)(eol - colon - 1));
        char *value = xstrdup(str_trim(raw_value));
        free(raw_value);
        req->headers[req->header_count].name = name;
        req->headers[req->header_count].value = value;
        req->header_count++;

        if (strcmp(name, "content-length") == 0) {
            int64_t n;
            /* Reject duplicates and non-numeric values (request smuggling defence). */
            if (has_content_length || !parse_int64(value, &n) || n < 0 || value[0] == '+') {
                return HTTP_PARSE_BAD_REQUEST;
            }
            if ((uint64_t)n > max_body) return HTTP_PARSE_BODY_TOO_LARGE;
            req->content_length = (size_t)n;
            has_content_length = true;
        } else if (strcmp(name, "transfer-encoding") == 0) {
            return HTTP_PARSE_NOT_IMPLEMENTED;
        }
        p = eol + 2;
    }

    const char *conn = http_header(req, "connection");
    if (req->version_minor == 1) {
        req->keep_alive = !(conn && str_eq_nocase(conn, "close"));
    } else {
        req->keep_alive = conn && str_eq_nocase(conn, "keep-alive");
    }
    return HTTP_PARSE_OK;
}

void http_request_set_body(http_request_t *req, const char *data, size_t len) {
    req->body = xstrndup(data, len);
    req->body_len = len;
}

void http_request_free(http_request_t *req) {
    free(req->method);
    free(req->path);
    free(req->query);
    free(req->body);
    for (int i = 0; i < req->header_count; i++) {
        free(req->headers[i].name);
        free(req->headers[i].value);
    }
    for (int i = 0; i < req->query_count; i++) {
        free(req->query_params[i].key);
        free(req->query_params[i].value);
    }
    for (int i = 0; i < req->path_param_count; i++) {
        free(req->path_params[i].key);
        free(req->path_params[i].value);
    }
    memset(req, 0, sizeof *req);
}

const char *http_header(const http_request_t *req, const char *name) {
    for (int i = 0; i < req->header_count; i++) {
        if (strcmp(req->headers[i].name, name) == 0) return req->headers[i].value;
    }
    return NULL;
}

const char *http_query(const http_request_t *req, const char *key) {
    for (int i = 0; i < req->query_count; i++) {
        if (strcmp(req->query_params[i].key, key) == 0) return req->query_params[i].value;
    }
    return NULL;
}

const char *http_path_param(const http_request_t *req, const char *key) {
    for (int i = 0; i < req->path_param_count; i++) {
        if (strcmp(req->path_params[i].key, key) == 0) return req->path_params[i].value;
    }
    return NULL;
}

void http_response_init(http_response_t *res) {
    memset(res, 0, sizeof *res);
    res->status = 200;
}

void http_response_free(http_response_t *res) {
    free(res->body);
    for (int i = 0; i < res->header_count; i++) {
        free(res->headers[i].name);
        free(res->headers[i].value);
    }
    memset(res, 0, sizeof *res);
}

void http_response_add_header(http_response_t *res, const char *name, const char *value) {
    if (res->header_count >= (int)(sizeof res->headers / sizeof res->headers[0])) return;
    /* Never let CR/LF into a header (response splitting). */
    if (strpbrk(name, "\r\n") || strpbrk(value, "\r\n")) return;
    res->headers[res->header_count].name = xstrdup(name);
    res->headers[res->header_count].value = xstrdup(value);
    res->header_count++;
}

void http_response_set_body(http_response_t *res, int status, const char *content_type, char *body) {
    free(res->body);
    res->status = status;
    res->content_type = content_type;
    res->body = body;
    res->body_len = body ? strlen(body) : 0;
}

const char *http_status_text(int status) {
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 411: return "Length Required";
    case 413: return "Content Too Large";
    case 415: return "Unsupported Media Type";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    default: return "Unknown";
    }
}

char *http_response_head(const http_response_t *res, bool keep_alive) {
    buf_t b;
    buf_init(&b);
    buf_printf(&b, "HTTP/1.1 %d %s\r\n", res->status, http_status_text(res->status));
    if (res->status != 204) {
        if (res->content_type) buf_printf(&b, "Content-Type: %s\r\n", res->content_type);
        buf_printf(&b, "Content-Length: %zu\r\n", res->body_len);
    }
    buf_printf(&b, "Connection: %s\r\n", keep_alive ? "keep-alive" : "close");
    buf_append_str(&b, "X-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n");
    for (int i = 0; i < res->header_count; i++) {
        buf_printf(&b, "%s: %s\r\n", res->headers[i].name, res->headers[i].value);
    }
    buf_append_str(&b, "\r\n");
    return buf_take(&b);
}
