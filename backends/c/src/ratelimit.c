#include "ratelimit.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define SLOTS 8192
#define PROBES 16
#define WINDOW 60

typedef struct {
    char key[96];
    int64_t window_start;
    int count;
} slot_t;

static slot_t slots[SLOTS];
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

static uint64_t fnv1a(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211ULL;
    }
    return h;
}

bool ratelimit_allow(const char *key, int limit_per_minute, int64_t now, int *retry_after) {
    if (limit_per_minute <= 0) return true;
    int64_t window = now - now % WINDOW;
    uint64_t h = fnv1a(key);

    pthread_mutex_lock(&mutex);
    slot_t *target = NULL;
    for (int i = 0; i < PROBES; i++) {
        slot_t *s = &slots[(h + (uint64_t)i) % SLOTS];
        if (strcmp(s->key, key) == 0) {
            target = s;
            break;
        }
        /* Reuse empty or stale slots. */
        if (!target && (s->key[0] == '\0' || s->window_start < window)) target = s;
    }
    bool allowed = true;
    if (target) {
        if (strcmp(target->key, key) != 0 || target->window_start != window) {
            snprintf(target->key, sizeof target->key, "%s", key);
            target->window_start = window;
            target->count = 0;
        }
        if (target->count >= limit_per_minute) {
            allowed = false;
            *retry_after = (int)(window + WINDOW - now);
        } else {
            target->count++;
        }
    }
    /* If every probed slot is hot we fail open rather than block legitimate users. */
    pthread_mutex_unlock(&mutex);
    return allowed;
}
