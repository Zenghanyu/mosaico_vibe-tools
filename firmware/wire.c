/* Small, bounded decoder for exactly the three fields of a question. No heap,
 * recursion, numeric coercion or silently truncated strings. */
#include "reply.h"
#include "device/activity.h"
#include <string.h>

typedef struct { const uint8_t *at, *end; } reader_t;
static bool take(reader_t *r, unsigned ch)
{
    if (r->at == r->end || *r->at != ch) return false;
    ++r->at;
    return true;
}
static void whitespace(reader_t *r)
{
    while (r->at < r->end && (*r->at == ' ' || *r->at == '\t' || *r->at == '\n' || *r->at == '\r')) ++r->at;
}
static bool token(reader_t *r, unsigned ch) { whitespace(r); return take(r, ch); }
static bool hex4(reader_t *r, uint32_t *out)
{
    if (r->end - r->at < 4) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t c = *r->at++;
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'A' && c <= 'F') c -= 'A' - 10;
        else if (c >= 'a' && c <= 'f') c -= 'a' - 10;
        else return false;
        v = v * 16 + c;
    }
    *out = v;
    return true;
}
static unsigned utf8_size(uint32_t cp)
{
    return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
}
static unsigned sequence_len(uint8_t c)
{
    return c < 0x80 ? 1 : c < 0xc2 ? 0 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : c < 0xf5 ? 4 : 0;
}
uint32_t reply_next_char(const char **at)
{
    const uint8_t *p = (const uint8_t *)*at;
    const unsigned n = sequence_len(*p);
    uint32_t cp = *p++ & (n == 1 ? 0x7f : (0x7f >> n));
    for (unsigned i = 1; i < n; ++i) cp = (cp << 6) | (*p++ & 0x3f);
    *at = (const char *)p;
    return cp;
}
static bool unicode_escape(reader_t *r, uint32_t *cp)
{
    if (!hex4(r, cp)) return false;
    if (*cp >= 0xd800 && *cp <= 0xdbff) {
        uint32_t lo;
        if (!take(r, '\\') || !take(r, 'u') || !hex4(r, &lo) || lo < 0xdc00 || lo > 0xdfff) return false;
        *cp = 0x10000 + ((*cp - 0xd800) << 10) + lo - 0xdc00;
    }
    return !(*cp >= 0xdc00 && *cp <= 0xdfff);
}
/* Raw flow labels share the question decoder's canonical UTF-8 checks,
 * but a backslash or quote is literal here (this is not JSON). */
static bool raw_char(reader_t *r, uint32_t *cp)
{
    const unsigned len = sequence_len(*r->at);
    if (!len || (size_t)(r->end - r->at) < len) return false;
    for (unsigned i = 1; i < len; i++) if ((r->at[i] & 0xc0) != 0x80) return false;
    const char *at = (const char *)r->at;
    *cp = reply_next_char(&at);
    r->at += len;
    return *cp <= 0x10ffff && (*cp < 0xd800 || *cp > 0xdfff) && len == utf8_size(*cp);
}
static bool codepoint(reader_t *r, uint32_t *cp)
{
    if (!take(r, '\\')) return raw_char(r, cp);
    if (take(r, 'u')) return unicode_escape(r, cp);
    if (r->at == r->end) return false;
    *cp = *r->at++;
    return *cp == '"' || *cp == '/' || *cp == '\\';
}
static bool string(reader_t *r, char *out, size_t capacity)
{
    if (!token(r, '"')) return false;
    size_t used = 0;
    bool has_text = false;
    while (!take(r, '"')) {
        uint32_t cp;
        if (r->at == r->end || !codepoint(r, &cp) || cp < 32 || (cp >= 0x7f && cp <= 0x9f)) return false;
        unsigned n = utf8_size(cp);
        if (used + n >= capacity) return false;
        has_text |= cp != ' ' && cp != 0x3000 && cp != 0xa0;
        for (unsigned i = n; i > 1; --i) { out[used + i - 1] = (char)(0x80 | (cp & 0x3f)); cp >>= 6; }
        static const uint8_t prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};
        out[used] = (char)(prefix[n] | cp);
        used += n;
    }
    out[used] = 0;
    return has_text;
}
static bool options(reader_t *r, reply_prompt_t *p)
{
    if (!token(r, '[')) return false;
    do {
        if (p->count == REPLY_MAX_OPTIONS || !string(r, p->options[p->count], sizeof(p->options[0]))) return false;
        for (unsigned i = 0; i < p->count; ++i)
            if (!strcmp(p->options[i], p->options[p->count])) return false;
        ++p->count;
    } while (token(r, ','));
    return p->count >= 2 && token(r, ']');
}
bool reply_parse(const char *data, size_t size, reply_prompt_t *out)
{
    if (!size || size > REPLY_BODY_BYTES) return false;
    reader_t r = {(const uint8_t *)data, (const uint8_t *)data + size};
    unsigned seen = 0;
    memset(out, 0, sizeof(*out));
    if (!token(&r, '{')) return false;
    do {
        char key[8];
        if (!string(&r, key, sizeof(key)) || !token(&r, ':')) return false;
        unsigned field = !strcmp(key, "id") ? 1 : !strcmp(key, "title") ? 2 : !strcmp(key, "options") ? 4 : 0;
        if (!field || (seen & field)) return false;
        seen |= field;
        if (field == 1 && (!string(&r, out->id, sizeof(out->id)) || !reply_uuid(out->id))) return false;
        if (field == 2 && !string(&r, out->title, sizeof(out->title))) return false;
        if (field == 4 && !options(&r, out)) return false;
    } while (token(&r, ','));
    if (!token(&r, '}')) return false;
    whitespace(&r);
    return r.at == r.end && seen == 7;
}

bool reply_parse_id(const char *data, size_t size, char id[37])
{
    if (!size || size > REPLY_BODY_BYTES) return false;
    reader_t r = {(const uint8_t *)data, (const uint8_t *)data + size};
    char key[3];
    if (!token(&r, '{') || !string(&r, key, sizeof(key)) || strcmp(key, "id") || !token(&r, ':') ||
        !string(&r, id, 37) || !reply_uuid(id) || !token(&r, '}')) return false;
    whitespace(&r);
    return r.at == r.end;
}

static void remove_flow(activity_t *a, unsigned i)
{
    --a->count;
    memmove(&a->flows[i], &a->flows[i+1], (a->count-i)*sizeof(flow_t));
    ++a->revision;
}
void activity_expire(activity_t *a, uint64_t now)
{
    for (unsigned i = a->count; i-- > 0;)
        if (now - a->flows[i].seen >= REPLY_LEASE_MS) remove_flow(a, i);
}
bool activity_tick_completion(activity_t *a, uint64_t now, bool can_display)
{
    bool changed = false;
    while (a->completed_count && (now - a->completions[0].seen >= 60000 ||
                                  (a->completion_until && now >= a->completion_until))) {
        --a->completed_count;
        memmove(a->completions, a->completions+1, a->completed_count*sizeof(completion_t));
        a->completion_until = 0;
        changed = true;
    }
    if (!can_display) a->completion_until = 0;
    else if (a->completed_count && !a->completion_until) a->completion_until = now + 4000;
    return changed;
}

int activity_put(activity_t *a, const char *data, size_t n, uint64_t now)
{
    if (n < 43 || n > FLOW_BODY_BYTES || data[36] != ' ') return 400;
    char id[37];
    memcpy(id, data, 36); id[36] = 0;
    if (!reply_uuid(id)) return 400;
    bool working = n >= 46 && !memcmp(data + 37, "working ", 8);
    bool done = !memcmp(data + 37, "done ", 5);
    if (!working && !done && memcmp(data + 37, "idle ", 5)) return 400;
    const char *name = data + (working ? 45 : 42);
    size_t bytes = data + n - name;
    if (!bytes || bytes > FLOW_LABEL_BYTES) return 400;
    reader_t r = {(const uint8_t *)name, (const uint8_t *)data + n};
    while (r.at != r.end) {
        uint32_t cp;
        if (!raw_char(&r, &cp) || cp < 32 || (cp >= 0x7f && cp <= 0x9f)) return 400;
    }
    activity_expire(a, now);
    unsigned i = 0;
    while (i < a->count && strcmp(a->flows[i].id, id)) ++i;
    if (!working) {
        if (i < a->count) {
            if (done && a->completed_count < FLOW_MAX) {
                completion_t *item = &a->completions[a->completed_count++];
                memcpy(item->label, name, bytes);
                item->label[bytes] = 0;
                item->seen = now;
            }
            remove_flow(a, i);
        }
        return 200;
    }
    if (i == FLOW_MAX) return 409;
    flow_t *f = &a->flows[i];
    if (i == a->count || strlen(f->label) != bytes || memcmp(f->label, name, bytes)) {
        if (i == a->count) { ++a->count; memcpy(f->id, id, sizeof(id)); }
        memcpy(f->label, name, bytes); f->label[bytes] = 0;
        ++a->revision;
    }
    f->seen = now;
    return 200;
}
