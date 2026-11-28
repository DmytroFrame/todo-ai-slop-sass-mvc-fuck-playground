#include "poller.h"

#include <stdlib.h>
#include <unistd.h>

#include "util.h"

#define POLLER_BATCH 256

#if defined(__linux__)
#include <sys/epoll.h>

struct poller {
    int fd;
};

poller_t *poller_create(void) {
    int fd = epoll_create1(EPOLL_CLOEXEC);
    if (fd < 0) return NULL;
    poller_t *p = xmalloc(sizeof *p);
    p->fd = fd;
    return p;
}

static bool epoll_set(poller_t *p, int op, int fd, void *data, bool oneshot) {
    /* EPOLLRDHUP: a peer's half-close wakes us up, recv() then returns 0. */
    struct epoll_event ev = {.events = EPOLLIN | EPOLLRDHUP | (oneshot ? EPOLLONESHOT : 0u),
                             .data.ptr = data};
    return epoll_ctl(p->fd, op, fd, &ev) == 0;
}

bool poller_add(poller_t *p, int fd, void *data, bool oneshot) {
    return epoll_set(p, EPOLL_CTL_ADD, fd, data, oneshot);
}

bool poller_rearm(poller_t *p, int fd, void *data) {
    return epoll_set(p, EPOLL_CTL_MOD, fd, data, true);
}

int poller_wait(poller_t *p, void **ready, int max, int timeout_ms) {
    struct epoll_event events[POLLER_BATCH];
    if (max > POLLER_BATCH) max = POLLER_BATCH;
    int n = epoll_wait(p->fd, events, max, timeout_ms);
    if (n < 0) return 0; /* EINTR: a signal; the caller re-checks its flags */
    for (int i = 0; i < n; i++) ready[i] = events[i].data.ptr;
    return n;
}

#else /* kqueue: macOS, FreeBSD, OpenBSD, NetBSD */
#include <sys/event.h>
#include <sys/time.h>

struct poller {
    int fd;
};

poller_t *poller_create(void) {
    int fd = kqueue();
    if (fd < 0) return NULL;
    poller_t *p = xmalloc(sizeof *p);
    p->fd = fd;
    return p;
}

static bool kqueue_set(poller_t *p, int fd, unsigned short flags, void *data) {
    struct kevent ev;
    /* EV_DISPATCH disables the filter after one delivery; EV_ENABLE re-arms it. */
    EV_SET(&ev, fd, EVFILT_READ, flags, 0, 0, data);
    return kevent(p->fd, &ev, 1, NULL, 0, NULL) == 0;
}

bool poller_add(poller_t *p, int fd, void *data, bool oneshot) {
    return kqueue_set(p, fd, EV_ADD | (oneshot ? EV_DISPATCH : 0), data);
}

bool poller_rearm(poller_t *p, int fd, void *data) {
    return kqueue_set(p, fd, EV_ENABLE | EV_DISPATCH, data);
}

int poller_wait(poller_t *p, void **ready, int max, int timeout_ms) {
    struct kevent events[POLLER_BATCH];
    if (max > POLLER_BATCH) max = POLLER_BATCH;
    struct timespec ts = {.tv_sec = timeout_ms / 1000, .tv_nsec = (long)(timeout_ms % 1000) * 1000000L};
    int n = kevent(p->fd, NULL, 0, events, max, timeout_ms < 0 ? NULL : &ts);
    if (n < 0) return 0;
    for (int i = 0; i < n; i++) ready[i] = events[i].udata;
    return n;
}

#endif

void poller_free(poller_t *p) {
    if (!p) return;
    close(p->fd);
    free(p);
}
