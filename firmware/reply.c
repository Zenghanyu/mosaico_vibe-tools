#include "reply.h"
#include <string.h>

bool reply_uuid(const char *id)
{
    if (strlen(id) != 36) return false;
    for (unsigned i = 0; i < 36; ++i) {
        const char c = id[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;
    }
    return true;
}

unsigned reply_pending_count(const reply_state_t *s)
{
    return s->waiting_count;
}

/* Return waiting_count on a miss. */
static unsigned waiting_index(const reply_state_t *s, const char *id)
{
    unsigned i = 0;
    while (i < s->waiting_count && strcmp(id, s->waiting[i].prompt.id)) ++i;
    return i;
}

static void remove_waiter(reply_state_t *s, unsigned i)
{
    --s->waiting_count;
    if (i < s->waiting_count)
        memmove(&s->waiting[i], &s->waiting[i + 1], (s->waiting_count - i) * sizeof(s->waiting[0]));
}

/* Called after pruning. Promotion neither grants a fresh lease nor inherits an answer. */
static void remove_front(reply_state_t *s)
{
    if (s->waiting_count) {
        s->prompt = s->waiting[0].prompt;
        s->last_seen_ms = s->waiting[0].last_seen_ms;
        remove_waiter(s, 0);
    } else {
        memset(&s->prompt, 0, sizeof(s->prompt));
        s->last_seen_ms = 0;
    }
    s->index = -1;
    ++s->version;
}

void reply_expire(reply_state_t *s, uint64_t now)
{
    for (unsigned i = s->waiting_count; i > 0; --i)
        if (now - s->waiting[i - 1].last_seen_ms >= REPLY_LEASE_MS) remove_waiter(s, i - 1);
    if (*s->prompt.id && now - s->last_seen_ms >= REPLY_LEASE_MS) remove_front(s);
}

static int repeat_put(const reply_prompt_t *stored, uint64_t *last_seen_ms, const reply_prompt_t *p, uint64_t now)
{
    if (strcmp(p->title, stored->title) || p->count != stored->count) return 409;
    for (unsigned i = 0; i < p->count; ++i)
        if (strcmp(p->options[i], stored->options[i])) return 409;
    *last_seen_ms = now;
    return 200;
}

int reply_put(reply_state_t *s, const reply_prompt_t *p, uint64_t now)
{
    reply_expire(s, now);
    if (!*s->prompt.id) {
        s->prompt = *p;
        s->index = -1;
        s->last_seen_ms = now;
        ++s->version;
        return 200;
    }
    if (!strcmp(p->id, s->prompt.id)) return repeat_put(&s->prompt, &s->last_seen_ms, p, now);
    unsigned i = waiting_index(s, p->id);
    if (i < s->waiting_count) return repeat_put(&s->waiting[i].prompt, &s->waiting[i].last_seen_ms, p, now);
    if (s->waiting_count == REPLY_QUEUE_CAPACITY - 1) return 429;
    s->waiting[i].prompt = *p;
    s->waiting[i].last_seen_ms = now;
    ++s->waiting_count;
    return 200;
}

int reply_poll(reply_state_t *s, const char *id, int *index, uint64_t now)
{
    reply_expire(s, now);
    if (*s->prompt.id && !strcmp(id, s->prompt.id)) {
        *index = s->index;
        s->last_seen_ms = now;
    } else {
        unsigned i = waiting_index(s, id);
        if (i == s->waiting_count) return 404;
        *index = -1;
        s->waiting[i].last_seen_ms = now;
    }
    return 200;
}

int reply_drop(reply_state_t *s, const char *id, uint64_t now)
{
    reply_expire(s, now);
    if (*s->prompt.id && !strcmp(id, s->prompt.id)) {
        remove_front(s);
    } else {
        unsigned i = waiting_index(s, id);
        if (i == s->waiting_count) return 404;
        remove_waiter(s, i);
    }
    return 200;
}

bool reply_choose(reply_state_t *s, const char *id, uint64_t version, unsigned index, uint64_t now)
{
    reply_expire(s, now);
    if (s->version != version || strcmp(id, s->prompt.id) || index >= s->prompt.count || s->index >= 0) return false;
    s->index = (int)index;
    ++s->version;
    return true;
}
