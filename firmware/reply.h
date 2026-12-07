#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define REPLY_TITLE_BYTES 160
#define REPLY_OPTION_BYTES 64
#define REPLY_MAX_OPTIONS 4
#define REPLY_LEASE_MS 15000
#define REPLY_QUEUE_CAPACITY 8     /* Includes the displayed question. */
#define REPLY_BODY_BYTES 3072

typedef struct {
    char id[37], title[REPLY_TITLE_BYTES + 1];
    char options[REPLY_MAX_OPTIONS][REPLY_OPTION_BYTES + 1];
    unsigned count;
} reply_prompt_t;

/* Waiting questions cannot hold an answer; only the front can be selected. */
typedef struct {
    reply_prompt_t prompt;
    uint64_t last_seen_ms;
} reply_waiter_t;

typedef struct {
    reply_prompt_t prompt;
    int index;                     /* -1 until physically selected */
    uint64_t last_seen_ms, version; /* Queue-only changes preserve the touch version. */
    reply_waiter_t waiting[REPLY_QUEUE_CAPACITY - 1]; /* Admission order. */
    unsigned waiting_count;
} reply_state_t;

bool reply_uuid(const char *id);
bool reply_parse(const char *data, size_t size, reply_prompt_t *out);
bool reply_parse_id(const char *data, size_t size, char id[37]);
/* Validated, NUL-terminated UTF-8 input only. */
uint32_t reply_next_char(const char **at);
/* Caller serializes access; clock is monotonic milliseconds. */
void reply_expire(reply_state_t *s, uint64_t now);
/* Number behind the front; call reply_expire first when taking a UI snapshot. */
unsigned reply_pending_count(const reply_state_t *s);
/* 200 admitted/renewed, 409 conflicting live id, 429 full (no reservation). */
int reply_put(reply_state_t *s, const reply_prompt_t *p, uint64_t now);
int reply_poll(reply_state_t *s, const char *id, int *index, uint64_t now);
int reply_drop(reply_state_t *s, const char *id, uint64_t now);
bool reply_choose(reply_state_t *s, const char *displayed_id, uint64_t version, unsigned index, uint64_t now);
