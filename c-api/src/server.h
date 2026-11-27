#ifndef TASKLY_SERVER_H
#define TASKLY_SERVER_H

#include "http.h"

typedef void (*http_handler_fn)(http_request_t *req, http_response_t *res);

/*
 * Listen on host:port and serve requests with a fixed pool of worker threads
 * until SIGINT/SIGTERM. Returns 0 on clean shutdown.
 */
int server_run(const char *host, int port, int workers, http_handler_fn handler);

#endif
