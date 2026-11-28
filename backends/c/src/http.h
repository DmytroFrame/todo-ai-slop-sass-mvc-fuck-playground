#ifndef TASKLY_HTTP_H
#define TASKLY_HTTP_H

#include <stdbool.h>
#include <stddef.h>

#define HTTP_MAX_HEADERS 64
#define HTTP_MAX_HEADER_BYTES (16 * 1024)
#define HTTP_MAX_QUERY_PARAMS 32
#define HTTP_MAX_PATH_PARAMS 4

typedef struct {
    char *name;   /* lowercased */
    char *value;
} http_header_t;

typedef struct {
    char *key;
    char *value;
} http_param_t;

typedef struct {
    char *method;
    char *path;           /* percent-decoded, without query string */
    char *query;          /* raw query string or NULL */
    int version_minor;    /* HTTP/1.x */
    http_header_t headers[HTTP_MAX_HEADERS];
    int header_count;
    http_param_t query_params[HTTP_MAX_QUERY_PARAMS];
    int query_count;
    http_param_t path_params[HTTP_MAX_PATH_PARAMS];
    int path_param_count;
    char *body;           /* NUL-terminated, may be NULL */
    size_t body_len;
    size_t content_length;
    bool keep_alive;
    char client_ip[64];
    double queue_ms;      /* time the complete request waited for a worker */
} http_request_t;

typedef struct {
    int status;
    char *body;           /* owned, may be NULL */
    size_t body_len;
    const char *content_type;
    http_header_t headers[16]; /* extra headers, owned */
    int header_count;
} http_response_t;

typedef enum {
    HTTP_PARSE_OK = 0,
    HTTP_PARSE_INCOMPLETE,       /* need more bytes for the header block */
    HTTP_PARSE_BAD_REQUEST,
    HTTP_PARSE_HEADERS_TOO_LARGE,
    HTTP_PARSE_BODY_TOO_LARGE,
    HTTP_PARSE_NOT_IMPLEMENTED,  /* e.g. chunked request bodies */
} http_parse_result_t;

/*
 * Parse the request line and headers from data[0..len).
 * On HTTP_PARSE_OK, *header_bytes is the size of the header block
 * (including the final CRLFCRLF) and req->content_length is set.
 * The body is attached separately with http_request_set_body().
 */
http_parse_result_t http_parse_head(const char *data, size_t len, size_t max_body,
                                    http_request_t *req, size_t *header_bytes);
void http_request_set_body(http_request_t *req, const char *data, size_t len);
void http_request_free(http_request_t *req);

const char *http_header(const http_request_t *req, const char *name);
const char *http_query(const http_request_t *req, const char *key);
const char *http_path_param(const http_request_t *req, const char *key);

/* Decode %XX and (optionally) '+' in place. Returns false on malformed escapes. */
bool http_url_decode(char *s, bool plus_as_space);

void http_response_init(http_response_t *res);
void http_response_free(http_response_t *res);
void http_response_add_header(http_response_t *res, const char *name, const char *value);
/* Takes ownership of body. */
void http_response_set_body(http_response_t *res, int status, const char *content_type, char *body);
const char *http_status_text(int status);

/* Serialize status line + headers (not the body). Caller frees. */
char *http_response_head(const http_response_t *res, bool keep_alive);

#endif
