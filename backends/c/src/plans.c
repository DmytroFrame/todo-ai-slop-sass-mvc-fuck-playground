#include "plans.h"

#include <string.h>

const plan_t PLANS[] = {
    {"free", "Free", 0, 50, 1, {"Up to 50 tasks", "1 API token", "Priorities & due dates", NULL}},
    {"pro", "Pro", 9, -1, 10, {"Unlimited tasks", "10 API tokens", "Priorities & due dates", "Priority support"}},
};
const int PLAN_COUNT = (int)(sizeof PLANS / sizeof PLANS[0]);

const plan_t *plan_find(const char *code) {
    for (int i = 0; code && i < PLAN_COUNT; i++) {
        if (strcmp(PLANS[i].code, code) == 0) return &PLANS[i];
    }
    return NULL;
}

const plan_t *plan_get(const char *code) {
    const plan_t *p = plan_find(code);
    return p ? p : &PLANS[0];
}

cJSON *plan_to_json(const plan_t *plan) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "code", plan->code);
    cJSON_AddStringToObject(o, "name", plan->name);
    cJSON_AddNumberToObject(o, "price_monthly", plan->price_monthly);
    if (plan->max_todos < 0) cJSON_AddNullToObject(o, "max_todos");
    else cJSON_AddNumberToObject(o, "max_todos", plan->max_todos);
    cJSON_AddNumberToObject(o, "max_api_tokens", plan->max_api_tokens);
    cJSON *features = cJSON_AddArrayToObject(o, "features");
    for (int i = 0; i < 4 && plan->features[i]; i++) {
        cJSON_AddItemToArray(features, cJSON_CreateString(plan->features[i]));
    }
    return o;
}
