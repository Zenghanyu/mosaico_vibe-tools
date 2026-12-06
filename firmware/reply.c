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

static void clear(reply_state_t *s)
{
    memset(&s->prompt, 0, sizeof(s->prompt));
    s->index = -1;
    ++s->version;
}

void reply_expire(reply_state_t *s, uint64_t now)
{
    if (*s->prompt.id && now - s->last_seen_ms >= REPLY_LEASE_MS) clear(s);
}

int reply_put(reply_state_t *s, const reply_prompt_t *p, uint64_t now)
{
    reply_expire(s, now);
    if (strcmp(p->id, s->prompt.id) == 0) {
        if (strcmp(p->title, s->prompt.title) || p->count != s->prompt.count) return 409;
        for (unsigned i = 0; i < p->count; i++)
            if (strcmp(p->options[i], s->prompt.options[i])) return 409;
    } else {
        s->prompt = *p;
        s->index = -1;
        ++s->version;
    }
    s->last_seen_ms = now;
    return 200;
}

int reply_poll(reply_state_t *s, const char *id, int *index, uint64_t now)
{
    reply_expire(s, now);
    if (!*s->prompt.id || strcmp(id, s->prompt.id)) return 404;
    *index = s->index;
    s->last_seen_ms = now;
    return 200;
}

int reply_drop(reply_state_t *s, const char *id, uint64_t now)
{
    reply_expire(s, now);
    if (!*s->prompt.id || strcmp(id, s->prompt.id)) return 404;
    clear(s);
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
