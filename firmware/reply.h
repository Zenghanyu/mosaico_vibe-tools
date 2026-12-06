#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define REPLY_TITLE_BYTES 160
#define REPLY_OPTION_BYTES 64
#define REPLY_MAX_OPTIONS 4
#define REPLY_LEASE_MS 15000
#define REPLY_BODY_BYTES 3072

typedef struct {
    char id[37], title[REPLY_TITLE_BYTES + 1];
    char options[REPLY_MAX_OPTIONS][REPLY_OPTION_BYTES + 1];
    unsigned count;
} reply_prompt_t;

typedef struct {
    reply_prompt_t prompt;
    int index;                     /* -1 until physically selected */
    uint64_t last_seen_ms, version; /* version changes only on visible updates */
} reply_state_t;

bool reply_uuid(const char *id);
bool reply_parse(const char *data, size_t size, reply_prompt_t *out);
bool reply_parse_id(const char *data, size_t size, char id[37]);
/* Validated, NUL-terminated UTF-8 input only. */
uint32_t reply_next_char(const char **at);
/* Caller serializes access; clock is monotonic milliseconds. */
void reply_expire(reply_state_t *s, uint64_t now);
int reply_put(reply_state_t *s, const reply_prompt_t *p, uint64_t now);
int reply_poll(reply_state_t *s, const char *id, int *index, uint64_t now);
int reply_drop(reply_state_t *s, const char *id, uint64_t now);
bool reply_choose(reply_state_t *s, const char *displayed_id, uint64_t version, unsigned index, uint64_t now);
