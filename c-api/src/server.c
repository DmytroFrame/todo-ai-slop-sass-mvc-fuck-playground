/*
 * Minimal HTTP/1.1 server on POSIX sockets.
 *
 * - The main thread accepts connections and pushes them onto a bounded queue.
 * - N worker threads each serve one connection at a time (keep-alive aware).
 * - Request bodies require Content-Length; chunked uploads get 501.
 *
 * Meant to run behind a reverse proxy (nginx, a cloud load balancer) that
 * terminates TLS and absorbs slow clients.
 */
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "config.h"
#include "util.h"

#define QUEUE_CAPACITY 1024
#define MAX_REQUESTS_PER_CONNECTION 1000
#define READ_CHUNK 8192

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef struct {
    int fd;
    char ip[64];
} conn_t;

static struct {
    conn_t items[QUEUE_CAPACITY];
    int head, tail, count;
    pthread_mutex_t mutex;
    pthread_cond_t not_empty;
} queue = {.mutex = PTHREAD_MUTEX_INITIALIZER, .not_empty = PTHREAD_COND_INITIALIZER};

static atomic_bool shutting_down;
static http_handler_fn app_handler;

static void on_signal(int sig) {
    (void)sig;
    atomic_store(&shutting_down, true);
}

static bool queue_push(conn_t c) {
    pthread_mutex_lock(&queue.mutex);
    bool ok = queue.count < QUEUE_CAPACITY;
    if (ok) {
        queue.items[queue.tail] = c;
        queue.tail = (queue.tail + 1) % QUEUE_CAPACITY;
        queue.count++;
        pthread_cond_signal(&queue.not_empty);
    }
    pthread_mutex_unlock(&queue.mutex);
    return ok;
}

/* Returns false when the server is shutting down and the queue is drained. */
static bool queue_pop(conn_t *out) {
    pthread_mutex_lock(&queue.mutex);
    while (queue.count == 0 && !atomic_load(&shutting_down)) {
        pthread_cond_wait(&queue.not_empty, &queue.mutex);
    }
    bool ok = queue.count > 0;
    if (ok) {
        *out = queue.items[queue.head];
        queue.head = (queue.head + 1) % QUEUE_CAPACITY;
        queue.count--;
    }
    pthread_mutex_unlock(&queue.mutex);
    return ok;
}

static bool send_all(int fd, const char *data, size_t len) {
    while (len > 0) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        data += n;
        len -= (size_t)n;
    }
    return true;
}

static bool send_response(int fd, const http_response_t *res, bool keep_alive, bool head_only) {
    char *head = http_response_head(res, keep_alive);
    bool ok = send_all(fd, head, strlen(head));
    free(head);
    if (ok && !head_only && res->body_len > 0) ok = send_all(fd, res->body, res->body_len);
    return ok;
}

/*
 * Close after an error response without losing it: if unread request bytes
 * remain, a plain close() makes the kernel send RST and the client may never
 * see our response. Half-close, drain briefly, then close.
 */
static void lingering_close(int fd) {
    shutdown(fd, SHUT_WR);
    char sink[4096];
    double deadline = now_monotonic_ms() + 1000;
    size_t drained = 0;
    while (now_monotonic_ms() < deadline && drained < 1024 * 1024) {
        struct pollfd pfd = {.fd = fd, .events = POLLIN};
        if (poll(&pfd, 1, 100) <= 0) continue;
        ssize_t n = recv(fd, sink, sizeof sink, 0);
        if (n <= 0) break;
        drained += (size_t)n;
    }
    close(fd);
}

static void send_error(int fd, int status, const char *message) {
    http_response_t res;
    http_response_init(&res);
    http_response_set_body(&res, status, "application/json",
                           xasprintf("{\"error\":\"%s\"}", message));
    send_response(fd, &res, false, false);
    http_response_free(&res);
}

/* Read more bytes into b; returns bytes read, 0 on EOF, -1 on error/timeout. */
static ssize_t read_more(int fd, buf_t *b) {
    char chunk[READ_CHUNK];
    for (;;) {
        ssize_t n = recv(fd, chunk, sizeof chunk, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n > 0) buf_append(b, chunk, (size_t)n);
        return n;
    }
}

static void log_request(const http_request_t *req, int status, double started) {
    log_info("%s %s %s %d %.1fms", req->client_ip, req->method, req->path, status,
             now_monotonic_ms() - started);
}

static void serve_connection(conn_t *c) {
    buf_t in;
    buf_init(&in);

    for (int served = 0; served < MAX_REQUESTS_PER_CONNECTION; served++) {
        http_request_t req;
        size_t header_bytes = 0;
        http_parse_result_t pr;

        /* Read until the header block is complete. */
        for (;;) {
            pr = http_parse_head(in.data, in.len, (size_t)g_config.max_body_bytes, &req, &header_bytes);
            if (pr != HTTP_PARSE_INCOMPLETE) break;
            http_request_free(&req);
            if (read_more(c->fd, &in) <= 0) goto done; /* EOF, idle timeout or error */
        }

        switch (pr) {
        case HTTP_PARSE_OK: break;
        case HTTP_PARSE_HEADERS_TOO_LARGE: send_error(c->fd, 431, "Request headers too large."); goto fail;
        case HTTP_PARSE_BODY_TOO_LARGE: send_error(c->fd, 413, "Request body too large."); goto fail;
        case HTTP_PARSE_NOT_IMPLEMENTED: send_error(c->fd, 501, "Chunked request bodies are not supported."); goto fail;
        default: send_error(c->fd, 400, "Malformed HTTP request."); goto fail;
        }

        double started = now_monotonic_ms();
        snprintf(req.client_ip, sizeof req.client_ip, "%s", c->ip);
        if (g_config.trust_proxy) {
            const char *xff = http_header(&req, "x-forwarded-for");
            if (xff) {
                /* Left-most address is the original client. */
                size_t n = strcspn(xff, ", ");
                if (n > 0 && n < sizeof req.client_ip) {
                    memcpy(req.client_ip, xff, n);
                    req.client_ip[n] = '\0';
                }
            }
        }

        /* Read the body. */
        size_t need = header_bytes + req.content_length;
        while (in.len < need) {
            if (read_more(c->fd, &in) <= 0) {
                http_request_free(&req);
                goto done;
            }
        }
        http_request_set_body(&req, in.data + header_bytes, req.content_length);

        /* Keep any pipelined bytes for the next request. */
        size_t rest = in.len - need;
        memmove(in.data, in.data + need, rest);
        in.len = rest;
        in.data[rest] = '\0';

        http_response_t res;
        http_response_init(&res);
        app_handler(&req, &res);

        bool keep_alive = req.keep_alive && !atomic_load(&shutting_down) &&
                          served + 1 < MAX_REQUESTS_PER_CONNECTION;
        bool head_only = strcmp(req.method, "HEAD") == 0;
        bool sent = send_response(c->fd, &res, keep_alive, head_only);
        log_request(&req, res.status, started);
        http_response_free(&res);
        http_request_free(&req);
        if (!sent || !keep_alive) goto done;
        continue;

    fail:
        http_request_free(&req);
        buf_free(&in);
        lingering_close(c->fd);
        return;
    }

done:
    buf_free(&in);
    close(c->fd);
}

static void *worker_main(void *arg) {
    (void)arg;
    conn_t c;
    while (queue_pop(&c)) serve_connection(&c);
    return NULL;
}

static int open_listener(const char *host, int port) {
    char port_str[16];
    snprintf(port_str, sizeof port_str, "%d", port);
    struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM, .ai_flags = AI_PASSIVE};
    struct addrinfo *res;
    int rc = getaddrinfo(host, port_str, &hints, &res);
    if (rc != 0) {
        log_error("getaddrinfo(%s): %s", host, gai_strerror(rc));
        return -1;
    }
    int fd = -1;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, 512) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) log_error("cannot listen on %s:%d: %s", host, port, strerror(errno));
    return fd;
}

static void configure_client_socket(int fd) {
    struct timeval tv = {.tv_sec = g_config.idle_timeout_sec};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}

static void peer_ip(const struct sockaddr_storage *ss, char *out, size_t out_len) {
    if (ss->ss_family == AF_INET) {
        inet_ntop(AF_INET, &((const struct sockaddr_in *)ss)->sin_addr, out, (socklen_t)out_len);
    } else if (ss->ss_family == AF_INET6) {
        inet_ntop(AF_INET6, &((const struct sockaddr_in6 *)ss)->sin6_addr, out, (socklen_t)out_len);
    } else {
        snprintf(out, out_len, "unknown");
    }
}

int server_run(const char *host, int port, int workers, http_handler_fn handler) {
    app_handler = handler;

    struct sigaction sa = {.sa_handler = on_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    int listen_fd = open_listener(host, port);
    if (listen_fd < 0) return 1;

    pthread_t *threads = xcalloc((size_t)workers, sizeof *threads);
    for (int i = 0; i < workers; i++) pthread_create(&threads[i], NULL, worker_main, NULL);
    log_info("listening on %s:%d with %d workers", host, port, workers);

    while (!atomic_load(&shutting_down)) {
        struct pollfd pfd = {.fd = listen_fd, .events = POLLIN};
        int ready = poll(&pfd, 1, 500); /* wake up regularly to notice shutdown */
        if (ready <= 0) continue;

        struct sockaddr_storage ss;
        socklen_t ss_len = sizeof ss;
        int fd = accept(listen_fd, (struct sockaddr *)&ss, &ss_len);
        if (fd < 0) continue;

        conn_t c = {.fd = fd};
        peer_ip(&ss, c.ip, sizeof c.ip);
        configure_client_socket(fd);
        if (!queue_push(c)) {
            send_error(fd, 503, "Server is busy, try again later.");
            close(fd);
        }
    }

    log_info("shutting down, finishing in-flight requests");
    close(listen_fd);
    pthread_mutex_lock(&queue.mutex);
    pthread_cond_broadcast(&queue.not_empty);
    pthread_mutex_unlock(&queue.mutex);
    for (int i = 0; i < workers; i++) pthread_join(threads[i], NULL);
    free(threads);
    return 0;
}
