#ifndef TASKLY_PLANS_H
#define TASKLY_PLANS_H

#include "cJSON.h"

typedef struct {
    const char *code;
    const char *name;
    int price_monthly;   /* USD, informational */
    int max_todos;       /* -1 means unlimited */
    int max_api_tokens;
    const char *features[4];
} plan_t;

extern const plan_t PLANS[];
extern const int PLAN_COUNT;

/* Falls back to the free plan for unknown codes. */
const plan_t *plan_get(const char *code);
/* NULL for unknown codes. */
const plan_t *plan_find(const char *code);
cJSON *plan_to_json(const plan_t *plan);

#endif
