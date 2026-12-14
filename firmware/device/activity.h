#pragma once
#include "reply.h"

#define FLOW_LABEL_BYTES 112
#define FLOW_MAX 8
#define FLOW_BODY_BYTES (36 + 1 + 7 + 1 + FLOW_LABEL_BYTES)
typedef struct {
    char id[37], label[FLOW_LABEL_BYTES + 1];
    uint64_t seen;
} flow_t;
typedef struct {
    char label[FLOW_LABEL_BYTES + 1];
    uint64_t seen;
} completion_t;
typedef struct {
    flow_t flows[FLOW_MAX];
    unsigned count, revision;
    completion_t completions[FLOW_MAX];
    unsigned completed_count;
    uint64_t completion_until;
} activity_t;
/* Caller holds LVGL lock. Revision changes only on visible list changes. */
void activity_expire(activity_t *a, uint64_t now);
int activity_put(activity_t *a, const char *data, size_t n, uint64_t now);
/* Present each notice for four seconds when no question takes priority. */
bool activity_tick_completion(activity_t *a, uint64_t now, bool can_display);
