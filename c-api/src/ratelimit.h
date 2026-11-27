#ifndef TASKLY_RATELIMIT_H
#define TASKLY_RATELIMIT_H

#include <stdbool.h>
#include <stdint.h>

/*
 * In-process fixed-window rate limiter (per key, per minute).
 * Returns true if the request is allowed; otherwise sets *retry_after (seconds).
 * State is per process: with several replicas, move this to Redis/Postgres.
 */
bool ratelimit_allow(const char *key, int limit_per_minute, int64_t now, int *retry_after);

#endif
