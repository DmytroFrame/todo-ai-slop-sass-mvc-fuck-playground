/*
 * Minimal HTTP/1.1 server on POSIX sockets: a reactor plus a worker pool.
 *
 * - The main thread runs the event loop (src/poller.c: epoll or kqueue). It owns
 *   the listening socket and every connection: non-blocking accept, reads into a
 *   per-connection buffer, incremental parsing of the request head, idle and
 *   lingering-close timers. An idle keep-alive connection costs a descriptor and
 *   a small struct, no thread.
 * - Once a whole request (head + Content-Length body) is buffered, the
 *   connection is queued for a fixed pool of worker threads. Handlers block
 *   (database, Argon2, SMTP); the worker also writes the response, then hands
 *   the connection back to the loop for the next (possibly pipelined) request.
 * - Request bodies require Content-Length; chunked uploads get 501.
 *
 * A connection is owned by exactly one side at a time: the loop (reading,
 * draining) or a worker (queued, busy). Its one-shot poller registration is
 * re-armed only by the loop, so a busy connection produces no events.
 *
 * Meant to run behind a reverse proxy (nginx, a cloud load balancer) that
 * terminates TLS and absorbs slow clients.
 */
#if defined(__linux__)
#define _GNU_SOURCE /* accept4 */
#endif
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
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
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include "config.h"
#include "poller.h"
#include "util.h"

#define MAX_REQUESTS_PER_CONNECTION 1000
#define READ_CHUNK 16384
#define READ_BUDGET (256 * 1024)  /* bytes read per readiness event, for fairness */
#define ACCEPT_BUDGET 256         /* connections accepted per readiness event */
#define LISTEN_BACKLOG 4096       /* the kernel caps it at somaxconn */
#define LINGER_MS 1000            /* lingering close: drain for at most 1 s ... */
#define LINGER_MAX_BYTES (1024 * 1024) /* ... or 1 MiB */
#define FD_RESERVE 64             /* descriptors kept for files, DNS, SMTP */

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef enum {
    CONN_READING,   /* loop: waiting for (the rest of) a request */
    CONN_BUSY,      /* worker: queued or being handled */
    CONN_DRAINING,  /* loop: error response sent, lingering close */
} conn_state_t;

typedef struct conn {
    int fd;
    conn_state_t state;
    char ip[64];
    buf_t in;                   /* unread request bytes; data is NULL while idle */
    http_request_t *req;        /* parsed head of the next request, or NULL */
    size_t head_bytes;
    int served;
    size_t drained;
    double deadline;            /* idle timeout or end of lingering close */
    double ready_at;            /* when the request was queued for a worker */
    bool keep_alive;            /* set by the worker: serve another request */
    struct conn_list *list;     /* timer list it is on, or NULL (loop only) */
    struct conn *prev, *next;
    struct conn *qnext;         /* work queue or done queue */
} conn_t;

/* Connections ordered by deadline: all entries share one timeout, so appending keeps the order. */
typedef struct conn_list {
    conn_t *head, *tail;
} conn_list_t;

/* A FIFO of connections passed between threads. */
typedef struct {
    conn_t *head, *tail;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
} conn_queue_t;

static struct {
    http_handler_fn handler;
    poller_t *poller;
    int listen_fd;
    int wake_fd[2];             /* self-pipe: workers and signals wake the loop */
    int spare_fd;               /* released to accept-and-reject when out of descriptors */
    int max_connections;
    int connections;            /* loop only */
    int in_flight;              /* handed to workers, not yet back (loop only) */
    conn_list_t idle, draining; /* loop only */
    conn_queue_t work;          /* loop -> workers */
    conn_queue_t done;          /* workers -> loop */
    bool stop_workers;          /* guarded by work.mutex */
} S;

/* Distinct addresses tell the loop's own descriptors from connections. */
static char listener_tag, wake_tag;

static atomic_bool shutting_down;

static void on_signal(int sig) {
    (void)sig;
    int saved = errno;
    atomic_store(&shutting_down, true);
    if (S.wake_fd[1] >= 0 && write(S.wake_fd[1], "s", 1) < 0) { /* full pipe: a wake-up is pending */ }
    errno = saved;
}

static void wake_loop(void) {
    if (write(S.wake_fd[1], "w", 1) < 0) { /* full pipe: a wake-up is pending */ }
}

static bool set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

/* ---- lists and queues ---- */

static void list_append(conn_list_t *l, conn_t *c) {
    c->list = l;
    c->next = NULL;
    c->prev = l->tail;
    if (l->tail) l->tail->next = c;
    else l->head = c;
    l->tail = c;
}

/* Take c off whichever timer list it is on. */
static void list_remove(conn_t *c) {
    conn_list_t *l = c->list;
    if (!l) return;
    c->list = NULL;
    if (c->prev) c->prev->next = c->next;
    else l->head = c->next;
    if (c->next) c->next->prev = c->prev;
    else l->tail = c->prev;
    c->prev = c->next = NULL;
}

static void queue_init(conn_queue_t *q) {
    q->head = q->tail = NULL;
    pthread_mutex_init(&q->mutex, NULL);
    pthread_cond_init(&q->cond, NULL);
}

static void queue_destroy(conn_queue_t *q) {
    pthread_mutex_destroy(&q->mutex);
    pthread_cond_destroy(&q->cond);
}

/* Caller holds q->mutex. Returns true if the queue was empty. */
static bool queue_push_locked(conn_queue_t *q, conn_t *c) {
    bool was_empty = q->head == NULL;
    c->qnext = NULL;
    if (q->tail) q->tail->qnext = c;
    else q->head = c;
    q->tail = c;
    return was_empty;
}

/* Detach the whole queue (caller holds q->mutex). */
static conn_t *queue_take_all_locked(conn_queue_t *q) {
    conn_t *all = q->head;
    q->head = q->tail = NULL;
    return all;
}

/* ---- sending ---- */

/*
 * Write all iovecs on a non-blocking socket, waiting for writability up to
 * IDLE_TIMEOUT each time the send buffer is full (like SO_SNDTIMEO before).
 */
static bool send_all_iov(int fd, struct iovec *iov, int iovcnt) {
    while (iovcnt > 0) {
        struct msghdr msg = {.msg_iov = iov, .msg_iovlen = iovcnt};
        ssize_t n = sendmsg(fd, &msg, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK) return false;
            struct pollfd pfd = {.fd = fd, .events = POLLOUT};
            int rc = poll(&pfd, 1, g_config.idle_timeout_sec * 1000);
            if (rc < 0 && errno == EINTR) continue;
            if (rc <= 0) return false;
            continue;
        }
        size_t left = (size_t)n;
        while (iovcnt > 0 && left >= iov->iov_len) {
            left -= iov->iov_len;
            iov++;
            iovcnt--;
        }
        if (iovcnt > 0) {
            iov->iov_base = (char *)iov->iov_base + left;
            iov->iov_len -= left;
        }
    }
    return true;
}

/* Head and body go out in one sendmsg(): one packet for small responses. */
static bool send_response(int fd, const http_response_t *res, bool keep_alive, bool head_only) {
    char *head = http_response_head(res, keep_alive);
    struct iovec iov[2] = {{.iov_base = head, .iov_len = strlen(head)},
                           {.iov_base = res->body, .iov_len = res->body_len}};
    bool ok = send_all_iov(fd, iov, !head_only && res->body_len > 0 ? 2 : 1);
    free(head);
    return ok;
}

/*
 * Error response from the loop thread, which must never block: a small reply
 * on a fresh socket fits the send buffer; if not, the client loses it.
 */
static void send_error_nonblocking(int fd, int status, const char *message) {
    http_response_t res;
    http_response_init(&res);
    http_response_set_body(&res, status, "application/json", xasprintf("{\"error\":\"%s\"}", message));
    char *head = http_response_head(&res, false);
    buf_t out;
    buf_init(&out);
    buf_append_str(&out, head);
    buf_append(&out, res.body, res.body_len);
    size_t off = 0;
    while (off < out.len) {
        ssize_t n = send(fd, out.data + off, out.len - off, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        off += (size_t)n;
    }
    buf_free(&out);
    free(head);
    http_response_free(&res);
}

/* ---- connection lifecycle (loop thread) ---- */

static void conn_drop_request(conn_t *c) {
    if (c->req) {
        http_request_free(c->req);
        free(c->req);
        c->req = NULL;
    }
}

static void conn_close(conn_t *c) {
    list_remove(c);
    close(c->fd);
    conn_drop_request(c);
    if (c->in.data) buf_free(&c->in);
    free(c);
    S.connections--;
}

static void conn_watch(conn_t *c) {
    if (!poller_rearm(S.poller, c->fd, c)) conn_close(c);
}

/* Back to waiting for bytes: restart the idle timer and re-arm. */
static void conn_wait_read(conn_t *c) {
    list_remove(c);
    c->deadline = now_monotonic_ms() + g_config.idle_timeout_sec * 1000.0;
    list_append(&S.idle, c);
    conn_watch(c);
}

/*
 * Close after an error response without losing it: if unread request bytes
 * remain, a plain close() makes the kernel send RST and the client may never
 * see our response. Half-close, then drain (in the loop) until EOF, 1 s or 1 MiB.
 */
static void conn_fail(conn_t *c, int status, const char *message) {
    send_error_nonblocking(c->fd, status, message);
    shutdown(c->fd, SHUT_WR);
    conn_drop_request(c);
    if (c->in.data) buf_free(&c->in);
    list_remove(c);
    c->state = CONN_DRAINING;
    c->drained = 0;
    c->deadline = now_monotonic_ms() + LINGER_MS;
    list_append(&S.draining, c);
    conn_watch(c);
}

static void conn_dispatch(conn_t *c) {
    list_remove(c);
    c->state = CONN_BUSY;
    c->ready_at = now_monotonic_ms();
    S.in_flight++;
    pthread_mutex_lock(&S.work.mutex);
    queue_push_locked(&S.work, c);
    pthread_cond_signal(&S.work.cond);
    pthread_mutex_unlock(&S.work.mutex);
}

typedef enum { ADVANCE_WAIT, ADVANCE_DONE } advance_t;

/*
 * Look at the buffered bytes: dispatch a complete request, answer a broken one
 * (the connection then drains), or report that more bytes are needed.
 */
static advance_t conn_advance(conn_t *c) {
    if (!c->req) {
        if (c->in.len == 0) return ADVANCE_WAIT;
        http_request_t *req = xmalloc(sizeof *req);
        size_t header_bytes = 0;
        http_parse_result_t pr = http_parse_head(c->in.data, c->in.len, (size_t)g_config.max_body_bytes,
                                                 req, &header_bytes);
        if (pr != HTTP_PARSE_OK) {
            http_request_free(req);
            free(req);
        }
        switch (pr) {
        case HTTP_PARSE_OK: break;
        case HTTP_PARSE_INCOMPLETE: return ADVANCE_WAIT;
        case HTTP_PARSE_HEADERS_TOO_LARGE: conn_fail(c, 431, "Request headers too large."); return ADVANCE_DONE;
        case HTTP_PARSE_BODY_TOO_LARGE: conn_fail(c, 413, "Request body too large."); return ADVANCE_DONE;
        case HTTP_PARSE_NOT_IMPLEMENTED: conn_fail(c, 501, "Chunked request bodies are not supported."); return ADVANCE_DONE;
        default: conn_fail(c, 400, "Malformed HTTP request."); return ADVANCE_DONE;
        }
        c->req = req;
        c->head_bytes = header_bytes;
    }
    if (c->in.len < c->head_bytes + c->req->content_length) return ADVANCE_WAIT;
    conn_dispatch(c);
    return ADVANCE_DONE;
}

static void on_drain_readable(conn_t *c) {
    char sink[READ_CHUNK];
    for (;;) {
        ssize_t n = recv(c->fd, sink, sizeof sink, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if (n <= 0) {
            conn_close(c);
            return;
        }
        c->drained += (size_t)n;
        if (c->drained >= LINGER_MAX_BYTES) {
            conn_close(c);
            return;
        }
    }
    conn_watch(c);
}

static void on_conn_readable(conn_t *c) {
    if (c->state == CONN_DRAINING) {
        on_drain_readable(c);
        return;
    }
    char chunk[READ_CHUNK];
    size_t total = 0;
    while (total < READ_BUDGET) {
        ssize_t n = recv(c->fd, chunk, sizeof chunk, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if (n <= 0) { /* EOF or error; a partial request is dropped */
            conn_close(c);
            return;
        }
        if (!c->in.data) buf_init(&c->in);
        buf_append(&c->in, chunk, (size_t)n);
        total += (size_t)n;
        /* Stop reading once a request is complete: pipelined bytes wait in the kernel. */
        if (conn_advance(c) == ADVANCE_DONE) return;
    }
    conn_wait_read(c);
}

/* A worker finished with c: serve the next pipelined request or wait for one. */
static void on_conn_returned(conn_t *c) {
    S.in_flight--;
    c->state = CONN_READING;
    if (!c->keep_alive || atomic_load(&shutting_down)) {
        conn_close(c);
        return;
    }
    if (conn_advance(c) == ADVANCE_DONE) return;
    if (c->in.len == 0 && c->in.data) buf_free(&c->in); /* idle connections hold no buffer */
    conn_wait_read(c);
}

static void on_wake(void) {
    char sink[256];
    while (read(S.wake_fd[0], sink, sizeof sink) > 0) {}
    pthread_mutex_lock(&S.done.mutex);
    conn_t *c = queue_take_all_locked(&S.done);
    pthread_mutex_unlock(&S.done.mutex);
    while (c) {
        conn_t *next = c->qnext;
        on_conn_returned(c);
        c = next;
    }
}

static void configure_client_socket(int fd) {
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

static int accept_one(struct sockaddr_storage *ss) {
    socklen_t ss_len = sizeof *ss;
#if defined(__linux__)
    return accept4(S.listen_fd, (struct sockaddr *)ss, &ss_len, SOCK_NONBLOCK | SOCK_CLOEXEC);
#else
    int fd = accept(S.listen_fd, (struct sockaddr *)ss, &ss_len);
    if (fd >= 0 && (!set_nonblocking(fd) || fcntl(fd, F_SETFD, FD_CLOEXEC) != 0)) {
        close(fd);
        errno = ECONNABORTED;
        return -1;
    }
    return fd;
#endif
}

static void reject_busy(int fd) {
    send_error_nonblocking(fd, 503, "Server is busy, try again later.");
    close(fd);
}

static void on_listener_readable(void) {
    for (int i = 0; i < ACCEPT_BUDGET; i++) {
        struct sockaddr_storage ss;
        int fd = accept_one(&ss);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            if ((errno == EMFILE || errno == ENFILE) && S.spare_fd >= 0) {
                /* Out of descriptors: free the spare one to accept and refuse,
                 * otherwise the pending connection keeps the listener readable. */
                close(S.spare_fd);
                fd = accept(S.listen_fd, NULL, NULL);
                if (fd >= 0) reject_busy(fd);
                S.spare_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
                continue;
            }
            return; /* EAGAIN: backlog empty */
        }
        if (S.connections >= S.max_connections) {
            reject_busy(fd);
            continue;
        }
        configure_client_socket(fd);
        conn_t *c = xcalloc(1, sizeof *c);
        c->fd = fd;
        c->state = CONN_READING;
        peer_ip(&ss, c->ip, sizeof c->ip);
        S.connections++;
        c->deadline = now_monotonic_ms() + g_config.idle_timeout_sec * 1000.0;
        list_append(&S.idle, c);
        if (!poller_add(S.poller, fd, c, true)) conn_close(c);
    }
}

/* Close connections whose deadline passed; returns ms until the next one (capped). */
static int expire_timers(void) {
    double now = now_monotonic_ms();
    while (S.idle.head && S.idle.head->deadline <= now) conn_close(S.idle.head);
    while (S.draining.head && S.draining.head->deadline <= now) conn_close(S.draining.head);
    double next = now + 1000;
    if (S.idle.head && S.idle.head->deadline < next) next = S.idle.head->deadline;
    if (S.draining.head && S.draining.head->deadline < next) next = S.draining.head->deadline;
    return (int)(next - now) + 1;
}

/* ---- workers ---- */

static void log_request(const http_request_t *req, int status, double started) {
    log_info("%s %s %s %d %.1fms", req->client_ip, req->method, req->path, status,
             now_monotonic_ms() - started);
}

/* Handle the one request buffered in c and write the response. */
static void serve_request(conn_t *c) {
    double started = now_monotonic_ms();
    http_request_t *req = c->req;
    c->req = NULL;
    req->queue_ms = started - c->ready_at;
    size_t need = c->head_bytes + req->content_length;
    http_request_set_body(req, c->in.data + c->head_bytes, req->content_length);

    /* Keep any pipelined bytes for the next request. */
    size_t rest = c->in.len - need;
    memmove(c->in.data, c->in.data + need, rest);
    c->in.len = rest;
    c->in.data[rest] = '\0';

    snprintf(req->client_ip, sizeof req->client_ip, "%s", c->ip);
    if (g_config.trust_proxy) {
        const char *xff = http_header(req, "x-forwarded-for");
        if (xff) {
            /* Left-most address is the original client. */
            size_t n = strcspn(xff, ", ");
            if (n > 0 && n < sizeof req->client_ip) {
                memcpy(req->client_ip, xff, n);
                req->client_ip[n] = '\0';
            }
        }
    }

    http_response_t res;
    http_response_init(&res);
    S.handler(req, &res);

    c->served++;
    bool keep_alive = req->keep_alive && !atomic_load(&shutting_down) &&
                      c->served < MAX_REQUESTS_PER_CONNECTION;
    bool head_only = strcmp(req->method, "HEAD") == 0;
    bool sent = send_response(c->fd, &res, keep_alive, head_only);
    log_request(req, res.status, started);
    http_response_free(&res);
    http_request_free(req);
    free(req);
    c->keep_alive = sent && keep_alive;
}

static void *worker_main(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&S.work.mutex);
        while (!S.work.head && !S.stop_workers) pthread_cond_wait(&S.work.cond, &S.work.mutex);
        conn_t *c = S.work.head;
        if (c) {
            S.work.head = c->qnext;
            if (!S.work.head) S.work.tail = NULL;
        }
        pthread_mutex_unlock(&S.work.mutex);
        if (!c) return NULL; /* stopping and nothing left */

        serve_request(c);

        pthread_mutex_lock(&S.done.mutex);
        bool was_empty = queue_push_locked(&S.done, c);
        pthread_mutex_unlock(&S.done.mutex);
        if (was_empty) wake_loop(); /* otherwise a wake-up is already on its way */
    }
}

/* ---- setup ---- */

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
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, LISTEN_BACKLOG) == 0 &&
            set_nonblocking(fd))
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) log_error("cannot listen on %s:%d: %s", host, port, strerror(errno));
    else fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

/*
 * Each connection is a descriptor: raise the soft RLIMIT_NOFILE towards the
 * hard limit and cap MAX_CONNECTIONS to what fits next to the pool's own.
 */
static int connection_limit(int workers) {
    int reserve = FD_RESERVE + g_config.db_pool_size + workers;
    rlim_t want = (rlim_t)g_config.max_connections + (rlim_t)reserve;
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) != 0) return g_config.max_connections;
    if (rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur < want) {
        rlim_t target = rl.rlim_max == RLIM_INFINITY || rl.rlim_max > want ? want : rl.rlim_max;
        struct rlimit raised = {.rlim_cur = target, .rlim_max = rl.rlim_max};
        bool ok = setrlimit(RLIMIT_NOFILE, &raised) == 0;
#ifdef OPEN_MAX
        /* macOS refuses a soft limit above OPEN_MAX when the hard one is unlimited. */
        if (!ok && target > OPEN_MAX) {
            raised.rlim_cur = target = OPEN_MAX;
            ok = setrlimit(RLIMIT_NOFILE, &raised) == 0;
        }
#endif
        if (ok) rl.rlim_cur = target;
    }
    if (rl.rlim_cur == RLIM_INFINITY || rl.rlim_cur >= want) return g_config.max_connections;
    long fit = (long)rl.rlim_cur - reserve;
    if (fit < 1) fit = 1;
    log_info("MAX_CONNECTIONS capped to %ld by the descriptor limit (ulimit -n %ld)", fit, (long)rl.rlim_cur);
    return (int)fit;
}

static bool open_wake_pipe(void) {
    if (pipe(S.wake_fd) != 0) return false;
    for (int i = 0; i < 2; i++) {
        if (!set_nonblocking(S.wake_fd[i]) || fcntl(S.wake_fd[i], F_SETFD, FD_CLOEXEC) != 0) return false;
    }
    return true;
}

int server_run(const char *host, int port, int workers, http_handler_fn handler) {
    memset(&S, 0, sizeof S);
    S.handler = handler;
    S.wake_fd[0] = S.wake_fd[1] = S.spare_fd = -1;
    atomic_store(&shutting_down, false);

    if (!open_wake_pipe()) {
        log_error("pipe: %s", strerror(errno));
        return 1;
    }
    S.poller = poller_create();
    S.listen_fd = open_listener(host, port);
    if (!S.poller || S.listen_fd < 0) {
        if (!S.poller) log_error("cannot create the event poller: %s", strerror(errno));
        if (S.listen_fd >= 0) close(S.listen_fd);
        poller_free(S.poller);
        close(S.wake_fd[0]);
        close(S.wake_fd[1]);
        return 1;
    }
    S.max_connections = connection_limit(workers);
    S.spare_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    poller_add(S.poller, S.listen_fd, &listener_tag, false);
    poller_add(S.poller, S.wake_fd[0], &wake_tag, false);
    queue_init(&S.work);
    queue_init(&S.done);

    struct sigaction sa = {.sa_handler = on_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    /* Workers (and threads they start) block the shutdown signals: the handler runs here or wherever, it only writes the pipe. */
    sigset_t block, saved;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &block, &saved);
    pthread_t *threads = xcalloc((size_t)workers, sizeof *threads);
    for (int i = 0; i < workers; i++) pthread_create(&threads[i], NULL, worker_main, NULL);
    pthread_sigmask(SIG_SETMASK, &saved, NULL);
    log_info("listening on %s:%d with %d workers, up to %d connections", host, port, workers,
             S.max_connections);

    /* Graceful shutdown: stop accepting, close idle connections, finish in-flight requests. */
    bool stopping = false;
    void *ready[256];
    int timeout = 0;
    while (!stopping || S.in_flight > 0 || S.draining.head) {
        int n = poller_wait(S.poller, ready, 256, timeout);
        for (int i = 0; i < n; i++) {
            if (ready[i] == &listener_tag) {
                if (!stopping) on_listener_readable();
            } else if (ready[i] == &wake_tag) {
                on_wake();
            } else {
                on_conn_readable(ready[i]);
            }
        }
        if (!stopping && atomic_load(&shutting_down)) {
            stopping = true;
            log_info("shutting down, finishing in-flight requests");
            close(S.listen_fd);
            S.listen_fd = -1;
            while (S.idle.head) conn_close(S.idle.head);
        }
        timeout = expire_timers();
    }

    pthread_mutex_lock(&S.work.mutex);
    S.stop_workers = true;
    pthread_cond_broadcast(&S.work.cond);
    pthread_mutex_unlock(&S.work.mutex);
    for (int i = 0; i < workers; i++) pthread_join(threads[i], NULL);
    free(threads);
    on_wake(); /* nothing should be left; close anything that is */

    queue_destroy(&S.work);
    queue_destroy(&S.done);
    poller_free(S.poller);
    if (S.spare_fd >= 0) close(S.spare_fd);
    /* The handler stays installed (a second SIGTERM must not kill the mailer drain): unhook it first. */
    int wake_w = S.wake_fd[1];
    S.wake_fd[1] = -1;
    close(wake_w);
    close(S.wake_fd[0]);
    return 0;
}
