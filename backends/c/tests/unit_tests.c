/*
 * Unit tests: the pure parts (parser, crypto, validation), the poller, and the
 * HTTP server core over loopback with a stub handler (no database).
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "crypto.h"
#include "http.h"
#include "jwt.h"
#include "poller.h"
#include "ratelimit.h"
#include "server.h"
#include "util.h"
#include "validate.h"

static int failures;
static int checks;

#define CHECK(cond)                                                       \
    do {                                                                  \
        checks++;                                                         \
        if (!(cond)) {                                                    \
            failures++;                                                   \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

#define CHECK_STR(a, b) CHECK((a) != NULL && strcmp((a), (b)) == 0)

static http_parse_result_t parse(const char *raw, http_request_t *req, size_t *hb) {
    return http_parse_head(raw, strlen(raw), 1024, req, hb);
}

static void test_http_parser(void) {
    http_request_t req;
    size_t hb;

    const char *raw = "POST /api/v1/todos/?status=done&q=hello%20world+x HTTP/1.1\r\n"
                      "Host: localhost\r\nContent-Type: application/json\r\n"
                      "Content-Length: 2\r\n\r\n{}";
    CHECK(parse(raw, &req, &hb) == HTTP_PARSE_OK);
    CHECK_STR(req.method, "POST");
    CHECK_STR(req.path, "/api/v1/todos/");
    CHECK_STR(http_query(&req, "status"), "done");
    CHECK_STR(http_query(&req, "q"), "hello world x");
    CHECK_STR(http_header(&req, "content-type"), "application/json");
    CHECK(req.content_length == 2);
    CHECK(hb == strlen(raw) - 2);
    CHECK(req.keep_alive);
    http_request_free(&req);

    CHECK(parse("GET / HTTP/1.1\r\nHost: x\r\n", &req, &hb) == HTTP_PARSE_INCOMPLETE);
    http_request_free(&req);

    CHECK(parse("GET / HTTP/1.0\r\n\r\n", &req, &hb) == HTTP_PARSE_OK);
    CHECK(!req.keep_alive);
    http_request_free(&req);

    CHECK(parse("GET / HTTP/1.1\r\nConnection: close\r\n\r\n", &req, &hb) == HTTP_PARSE_OK);
    CHECK(!req.keep_alive);
    http_request_free(&req);

    /* Malformed or hostile input */
    const char *bad[] = {
        "GET\r\n\r\n",
        "GET / HTTP/2.0\r\n\r\n",
        "GET noslash HTTP/1.1\r\n\r\n",
        "G@T / HTTP/1.1\r\n\r\n",
        "GET / HTTP/1.1\r\nNoColon\r\n\r\n",
        "GET / HTTP/1.1\r\nContent-Length: abc\r\n\r\n",
        "GET / HTTP/1.1\r\nContent-Length: -1\r\n\r\n",
        "GET / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\n",
        "GET /%zz HTTP/1.1\r\n\r\n",
        "GET /a%00b HTTP/1.1\r\n\r\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        http_parse_result_t r = parse(bad[i], &req, &hb);
        if (r != HTTP_PARSE_BAD_REQUEST) fprintf(stderr, "  expected 400 for case %zu\n", i);
        CHECK(r == HTTP_PARSE_BAD_REQUEST);
        http_request_free(&req);
    }

    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 999999\r\n\r\n", &req, &hb) == HTTP_PARSE_BODY_TOO_LARGE);
    http_request_free(&req);
    CHECK(parse("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", &req, &hb) == HTTP_PARSE_NOT_IMPLEMENTED);
    http_request_free(&req);

    /* Header block over the limit without a terminator */
    size_t big_len = HTTP_MAX_HEADER_BYTES + 10;
    char *big = xmalloc(big_len + 1);
    memset(big, 'a', big_len);
    memcpy(big, "GET / HTTP/1.1\r\nX: ", 19);
    big[big_len] = '\0';
    CHECK(http_parse_head(big, big_len, 1024, &req, &hb) == HTTP_PARSE_HEADERS_TOO_LARGE);
    http_request_free(&req);
    free(big);
}

static void test_response_head(void) {
    http_response_t res;
    http_response_init(&res);
    http_response_set_body(&res, 201, "application/json", xstrdup("{\"a\":1}"));
    http_response_add_header(&res, "X-Test", "yes");
    http_response_add_header(&res, "X-Evil", "a\r\nSet-Cookie: x=1"); /* must be dropped */
    char *head = http_response_head(&res, true);
    CHECK(strstr(head, "HTTP/1.1 201 Created\r\n") == head);
    CHECK(strstr(head, "Content-Length: 7\r\n") != NULL);
    CHECK(strstr(head, "X-Test: yes\r\n") != NULL);
    CHECK(strstr(head, "Set-Cookie") == NULL);
    free(head);
    http_response_free(&res);
}

static void test_base64(void) {
    char *e = base64url_encode((const unsigned char *)"hello?>", 7);
    CHECK_STR(e, "aGVsbG8_Pg");
    size_t n;
    unsigned char *d = base64url_decode(e, strlen(e), &n);
    CHECK(d && n == 7 && memcmp(d, "hello?>", 7) == 0);
    free(d);
    free(e);
    CHECK(base64url_decode("a$b", 3, &n) == NULL);

    char *std = base64_encode((const unsigned char *)"ab", 2);
    CHECK_STR(std, "YWI=");
    free(std);
}

static void test_sha256(void) {
    char hex[65];
    crypto_sha256_hex("abc", hex);
    CHECK_STR(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

static void test_passwords(void) {
    const argon2_params_t fast = {64, 1, 1};
    const argon2_params_t spec_default = {19456, 2, 1};

    /* Reference vector from `openssl kdf … ARGON2ID` (password, salt "somesaltsomesalt").
       The Rust backend checks the same vector, so both write interchangeable hashes. */
    const char *reference = "$argon2id$v=19$m=19456,t=2,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV+9ZxztmHFTdb7J0WQsnj2V8bZaqyPptE";
    CHECK(password_verify("password", reference));
    CHECK(!password_verify("Password", reference));
    CHECK(!password_needs_rehash(reference, &spec_default));
    CHECK(password_needs_rehash(reference, &fast));

    char *h = password_hash("s3cret-pass", &fast);
    CHECK(h && strncmp(h, "$argon2id$v=19$m=64,t=1,p=1$", 28) == 0);
    CHECK(password_verify("s3cret-pass", h));
    CHECK(!password_verify("s3cret-pasS", h));
    char *h2 = password_hash("s3cret-pass", &fast);
    CHECK(h2 && strcmp(h, h2) != 0); /* random salt */
    free(h);
    free(h2);

    /* Legacy hashes generated by Django's PBKDF2PasswordHasher are still accepted. */
    const char *django = "pbkdf2_sha256$1000$fixedsalt123$YbusbZu8NpGqRFJAQDmlZLfWEDrLPIZul0i4KoCxvqk=";
    CHECK(password_verify("correct horse battery", django));
    CHECK(!password_verify("wrong", django));
    CHECK(password_needs_rehash(django, &spec_default));

    const char *garbage[] = {"", "garbage", "md5$1$a$b", "pbkdf2_sha256$0$s$h", "$argon2id$nope",
                             "$argon2i$v=19$m=64,t=1,p=1$c29tZXNhbHQ$aGFzaGhhc2hoYXNoaGFzaA",
                             "$argon2id$v=19$m=1,t=1,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV+9ZxztmHFTdb7J0WQsnj2V8bZaqyPptE"};
    for (size_t i = 0; i < sizeof garbage / sizeof garbage[0]; i++) CHECK(!password_verify("x", garbage[i]));
}

static void test_jwt(void) {
    const char *secret = "0123456789abcdef0123456789abcdef";
    jwt_claims_t c = {.user_id = 42, .session_id = 7, .issued_at = 1000, .expires_at = 2000};
    char *tok = jwt_sign(&c, secret);
    jwt_claims_t out;
    CHECK(jwt_verify(tok, secret, 1500, &out));
    CHECK(out.user_id == 42 && out.session_id == 7 && out.expires_at == 2000);

    CHECK(!jwt_verify(tok, secret, 2000, &out));                 /* expired */
    CHECK(!jwt_verify(tok, "another-secret-another-secret-xx", 1500, &out));

    /* Tamper with the payload: signature must fail. */
    char *tampered = xstrdup(tok);
    char *dot = strchr(tampered, '.');
    dot[3] = dot[3] == 'A' ? 'B' : 'A';
    CHECK(!jwt_verify(tampered, secret, 1500, &out));
    free(tampered);

    /* alg=none with an empty signature must be rejected. */
    char *none_hdr = base64url_encode((const unsigned char *)"{\"alg\":\"none\"}", 14);
    char *body = xstrndup(strchr(tok, '.') + 1, (size_t)(strrchr(tok, '.') - strchr(tok, '.') - 1));
    char *none = xasprintf("%s.%s.", none_hdr, body);
    CHECK(!jwt_verify(none, secret, 1500, &out));
    free(none_hdr);
    free(body);
    free(none);

    CHECK(!jwt_verify("a.b", secret, 1500, &out));
    CHECK(!jwt_verify("", secret, 1500, &out));
    CHECK(!jwt_verify("a.b.c.d", secret, 1500, &out));
    free(tok);
}

static void test_validation(void) {
    char e1[] = "Alice@Example.COM";
    CHECK(validate_email(e1) == NULL);
    CHECK_STR(e1, "alice@example.com");
    char e2[] = "no-at-sign";
    CHECK(validate_email(e2) != NULL);
    char e3[] = "a@b";
    CHECK(validate_email(e3) != NULL);
    char e4[] = "a b@example.com";
    CHECK(validate_email(e4) != NULL);
    char e5[] = "a@@example.com";
    CHECK(validate_email(e5) != NULL);

    CHECK(validate_password("short", NULL) != NULL);
    CHECK(validate_password("1234567890", NULL) != NULL);
    CHECK(validate_password("password", NULL) != NULL);
    CHECK(validate_password("xxalicexx99", "alice@example.com") != NULL);
    CHECK(validate_password("Sup3r-secret-pass", "alice@example.com") == NULL);

    CHECK(validate_date("2024-02-29"));
    CHECK(!validate_date("2023-02-29"));
    CHECK(!validate_date("2024-13-01"));
    CHECK(!validate_date("2024-1-01"));
    CHECK(!validate_date("abcd-ef-gh"));

    CHECK(utf8_valid("Привіт ✓"));
    CHECK(utf8_length("Привіт ✓") == 8);
    CHECK(!utf8_valid("\xC0\xAF"));        /* overlong */
    CHECK(!utf8_valid("\xED\xA0\x80"));    /* surrogate */
    CHECK(!utf8_valid("\xFF"));
}

static void test_ratelimit(void) {
    int retry = 0;
    for (int i = 0; i < 3; i++) CHECK(ratelimit_allow("test|1.2.3.4", 3, 120, &retry));
    CHECK(!ratelimit_allow("test|1.2.3.4", 3, 130, &retry));
    CHECK(retry == 50);
    CHECK(ratelimit_allow("test|5.6.7.8", 3, 130, &retry));  /* other key */
    CHECK(ratelimit_allow("test|1.2.3.4", 3, 180, &retry));  /* next window */
}

static void test_poller(void) {
    poller_t *p = poller_create();
    CHECK(p != NULL);
    int a[2], b[2];
    CHECK(pipe(a) == 0 && pipe(b) == 0);
    int tag_a = 0, tag_b = 0;
    void *ready[8];
    CHECK(poller_add(p, a[0], &tag_a, true));
    CHECK(poller_add(p, b[0], &tag_b, false));
    CHECK(poller_wait(p, ready, 8, 0) == 0);

    CHECK(write(a[1], "x", 1) == 1);
    CHECK(poller_wait(p, ready, 8, 1000) == 1 && ready[0] == &tag_a);
    CHECK(poller_wait(p, ready, 8, 0) == 0);  /* one-shot: silent until re-armed */
    CHECK(poller_rearm(p, a[0], &tag_a));
    CHECK(poller_wait(p, ready, 8, 1000) == 1 && ready[0] == &tag_a);

    CHECK(write(b[1], "y", 1) == 1);          /* level-triggered: reported while readable */
    CHECK(poller_wait(p, ready, 8, 1000) == 1 && ready[0] == &tag_b);
    CHECK(poller_wait(p, ready, 8, 1000) == 1 && ready[0] == &tag_b);
    for (int i = 0; i < 2; i++) {
        close(a[i]);
        close(b[i]);
    }
    poller_free(p);
}

/* ---- server over loopback ---- */

static int server_port;
static int server_rc = -1;

/* Echoes "METHOD PATH BODYLEN"; /slow takes 300 ms. */
static void stub_handler(http_request_t *req, http_response_t *res) {
    if (strcmp(req->path, "/slow") == 0) nanosleep(&(struct timespec){.tv_nsec = 300000000L}, NULL);
    http_response_set_body(res, 200, "text/plain", xasprintf("%s %s %zu", req->method, req->path, req->body_len));
}

static void *server_thread(void *arg) {
    (void)arg;
    server_rc = server_run("127.0.0.1", server_port, 2, stub_handler);
    return NULL;
}

static void sleep_ms(long ms) {
    nanosleep(&(struct timespec){.tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L}, NULL);
}

static int free_port(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof sa;
    bind(fd, (struct sockaddr *)&sa, sizeof sa);
    getsockname(fd, (struct sockaddr *)&sa, &len);
    close(fd);
    return ntohs(sa.sin_port);
}

static int dial(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons((uint16_t)server_port),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }
    struct timeval tv = {.tv_sec = 3};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return fd;
}

static void say(int fd, const char *s) {
    CHECK(send(fd, s, strlen(s), 0) == (ssize_t)strlen(s));
}

/* Read one response (head + Content-Length body); caller frees. NULL on EOF/timeout. */
static char *read_response(int fd) {
    buf_t b;
    buf_init(&b);
    char chunk[4096];
    for (;;) {
        char *end = strstr(b.data, "\r\n\r\n");
        if (end) {
            const char *cl = strstr(b.data, "Content-Length: ");
            size_t need = (size_t)(end - b.data) + 4 + (cl && cl < end ? strtoul(cl + 16, NULL, 10) : 0);
            if (b.len >= need) return buf_take(&b);
        }
        ssize_t n = recv(fd, chunk, 1, 0); /* byte by byte: never consume the next response */
        if (n <= 0) break;
        buf_append(&b, chunk, (size_t)n);
    }
    buf_free(&b);
    return NULL;
}

/* Read until the server closes; caller frees. */
static char *read_all(int fd) {
    buf_t b;
    buf_init(&b);
    char chunk[4096];
    ssize_t n;
    while ((n = recv(fd, chunk, sizeof chunk, 0)) > 0) buf_append(&b, chunk, (size_t)n);
    return buf_take(&b);
}

static char *exchange(const char *raw) {
    int fd = dial();
    say(fd, raw);
    char *resp = read_all(fd);
    close(fd);
    return resp;
}

static bool status_is(const char *resp, const char *status) {
    return resp && strncmp(resp, "HTTP/1.1 ", 9) == 0 && strncmp(resp + 9, status, 3) == 0;
}

static void test_server(void) {
    enum { IDLE = 40, MAX_CONNS = 50 };
    g_config.max_body_bytes = 1024;
    g_config.idle_timeout_sec = 1;
    g_config.max_connections = MAX_CONNS;
    g_config.db_pool_size = 1;
    server_port = free_port();
    pthread_t thread;
    pthread_create(&thread, NULL, server_thread, NULL);
    int probe = -1;
    for (int i = 0; i < 200 && probe < 0; i++) {
        probe = dial();
        if (probe < 0) sleep_ms(10);
    }
    CHECK(probe >= 0);
    close(probe);
    sleep_ms(50);

    /* Far more idle keep-alive connections than workers, all served, twice each. */
    int fds[IDLE];
    for (int i = 0; i < IDLE; i++) CHECK((fds[i] = dial()) >= 0);
    for (int round = 0; round < 2; round++) {
        for (int i = IDLE - 1; i >= 0; i--) {
            char req[64], want[64];
            snprintf(req, sizeof req, "GET /%d HTTP/1.1\r\nHost: x\r\n\r\n", i);
            snprintf(want, sizeof want, "GET /%d 0", i);
            say(fds[i], req);
            char *resp = read_response(fds[i]);
            CHECK(status_is(resp, "200") && strstr(resp, want) && strstr(resp, "Connection: keep-alive"));
            free(resp);
        }
    }

    /* MAX_CONNECTIONS: the connection over the limit gets 503 and is closed. */
    int extra[MAX_CONNS - IDLE];
    for (int i = 0; i < MAX_CONNS - IDLE; i++) CHECK((extra[i] = dial()) >= 0);
    sleep_ms(50);
    int over = dial();
    char *busy = read_all(over);
    CHECK(status_is(busy, "503"));
    free(busy);
    close(over);
    for (int i = 0; i < MAX_CONNS - IDLE; i++) close(extra[i]);
    for (int i = 0; i < IDLE; i++) close(fds[i]);
    sleep_ms(100);

    /* Pipelining: in order; HEAD without a body; Connection: close ends it. */
    char *resp = exchange("GET /a HTTP/1.1\r\nHost: x\r\n\r\n"
                          "POST /b HTTP/1.1\r\nHost: x\r\nContent-Length: 3\r\n\r\nabc"
                          "HEAD /c HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n"
                          "GET /never HTTP/1.1\r\nHost: x\r\n\r\n");
    const char *a = strstr(resp, "GET /a 0"), *b = strstr(resp, "POST /b 3");
    CHECK(a && b && a < b);
    CHECK(!strstr(resp, "HEAD /c") && !strstr(resp, "/never"));
    CHECK(strstr(resp, "Connection: close") && resp[strlen(resp) - 1] == '\n');
    free(resp);

    /* A body that arrives in pieces. */
    int fd = dial();
    say(fd, "POST /split HTTP/1.1\r\nHost: x\r\nContent-");
    sleep_ms(30);
    say(fd, "Length: 5\r\n\r\nab");
    sleep_ms(30);
    say(fd, "cde");
    resp = read_response(fd);
    CHECK(status_is(resp, "200") && strstr(resp, "POST /split 5"));
    free(resp);
    close(fd);

    /* Errors are answered, then the connection is closed (after draining). */
    resp = exchange("GARBAGE\r\n\r\n");
    CHECK(status_is(resp, "400"));
    free(resp);
    resp = exchange("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n");
    CHECK(status_is(resp, "501"));
    free(resp);
    resp = exchange("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 99999\r\n\r\n");
    CHECK(status_is(resp, "413"));
    free(resp);
    buf_t big;
    buf_init(&big);
    buf_append_str(&big, "GET / HTTP/1.1\r\nHost: x\r\nX: ");
    for (int i = 0; i < 20000; i++) buf_append(&big, "a", 1);
    buf_append_str(&big, "\r\n\r\n");
    resp = exchange(big.data);
    CHECK(status_is(resp, "431"));
    free(resp);
    buf_free(&big);

    /* Idle keep-alive connections are closed after IDLE_TIMEOUT. */
    fd = dial();
    double started = now_monotonic_ms();
    char c;
    CHECK(recv(fd, &c, 1, 0) == 0);
    double waited = now_monotonic_ms() - started;
    CHECK(waited > 800 && waited < 2500);
    close(fd);

    /* SIGTERM: the in-flight request completes (with Connection: close), then exit 0. */
    fd = dial();
    say(fd, "GET /slow HTTP/1.1\r\nHost: x\r\n\r\n");
    sleep_ms(100);
    kill(getpid(), SIGTERM);
    resp = read_response(fd);
    CHECK(status_is(resp, "200") && strstr(resp, "GET /slow 0") && strstr(resp, "Connection: close"));
    free(resp);
    close(fd);
    pthread_join(thread, NULL);
    CHECK(server_rc == 0);
    CHECK(dial() < 0);
}

int main(void) {
    setenv("LOG_LEVEL", "warn", 1);
    test_http_parser();
    test_response_head();
    test_base64();
    test_sha256();
    test_passwords();
    test_jwt();
    test_validation();
    test_ratelimit();
    test_poller();
    test_server();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
