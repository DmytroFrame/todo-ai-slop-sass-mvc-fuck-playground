#ifndef TASKLY_POLLER_H
#define TASKLY_POLLER_H

#include <stdbool.h>

/*
 * Readiness notification for the event loop: epoll on Linux, kqueue on the BSDs
 * and macOS. Only read readiness is watched (responses are written by workers).
 *
 * A one-shot registration is disarmed after it fires once and stays silent
 * (including hang-ups) until poller_rearm(), so a connection handed to a worker
 * cannot produce events while the worker owns it.
 *
 * Closing a descriptor removes it from the poller.
 */
typedef struct poller poller_t;

poller_t *poller_create(void);
void poller_free(poller_t *p);

/* Watch fd for readability; data comes back from poller_wait(). */
bool poller_add(poller_t *p, int fd, void *data, bool oneshot);
/* Re-enable a one-shot registration after it fired. */
bool poller_rearm(poller_t *p, int fd, void *data);

/*
 * Wait up to timeout_ms (-1: forever) and store the data pointers of ready
 * descriptors in ready[0..max). Returns their count; 0 on timeout or EINTR.
 */
int poller_wait(poller_t *p, void **ready, int max, int timeout_ms);

#endif
