#include "device/activity.h"
#include "reply.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define A "abcdef01-2345-6789-abcd-ef0123456789"
#define B "abcdef02-2345-6789-abcd-ef0123456789"
#define JSON_HEAD "{\"id\":\"" A "\",\"title\":\""
#define OPTS "\",\"options\":[\"one\",\"two\"]}"
static bool parse(const char *s, reply_prompt_t *p) { return reply_parse(s, strlen(s), p); }
static void wire(void)
{
    reply_prompt_t p;
    assert(parse("  { \"options\":[\"好\", \"\\u4e0d\"],\"title\":\"Use \\uD83D\\uDE42?\", \"id\":\"" A "\"}\t", &p));
    assert(p.count == 2 && !strcmp(p.options[1], "不") && !strcmp(p.title, "Use 🙂?"));
    const char *bad[] = {JSON_HEAD "\\u0000hidden" OPTS, JSON_HEAD "\\udfff" OPTS,
        JSON_HEAD "\\ud800" OPTS, JSON_HEAD "\\ud800\\u0100" OPTS, JSON_HEAD "\xc0\x80" OPTS,
        JSON_HEAD "\xf4\x90\x80\x80" OPTS, JSON_HEAD "\xe0\x80\xaf" OPTS, JSON_HEAD "\xed\xa0\x80" OPTS,
        JSON_HEAD "\t" OPTS, JSON_HEAD " \" , \"options\":[\"yes\",\"no\"]}", JSON_HEAD "X" OPTS "{}",
        JSON_HEAD "X\",\"options\":[\"A\"]}", JSON_HEAD "X\",\"options\":[\"A\",\"B\",\"C\",\"D\",\"E\"]}",
        JSON_HEAD "X\",\"options\":[\"A\",\"A\"]}", JSON_HEAD "X\",\"title\":\"Y" OPTS,
        JSON_HEAD "X\",\"options\":[1,2]}", JSON_HEAD "X\",\"options\":[\"Y\",\"Z\"],\"cmd\":true}", NULL};
    for (const char **bad_case = bad; *bad_case; ++bad_case) assert(!parse(*bad_case, &p));
    char long_text[200]; memset(long_text, 'w', sizeof(long_text));
    char form[512];
    long_text[161] = 0;
    snprintf(form, sizeof(form), "%s%s%s", JSON_HEAD, long_text, OPTS);
    assert(!parse(form, &p));
    long_text[160] = 0;
    snprintf(form, sizeof(form), "%s%s%s", JSON_HEAD, long_text, OPTS);
    assert(parse(form, &p));
    for (size_t n = 0; n < strlen(form); n++) assert(!reply_parse(form, n, &p));
    long_text[65] = 0;
    snprintf(form, sizeof(form), "%sX\",\"options\":[\"%s\",\"B\"]}", JSON_HEAD, long_text);
    assert(!parse(form, &p));
    long_text[64] = 0;
    snprintf(form, sizeof(form), "%sX\",\"options\":[\"%s\",\"B\"]}", JSON_HEAD, long_text);
    assert(parse(form, &p));
    char id[37];
    const char *selector = "{\"id\":\"" B "\"}\n";
    assert(reply_parse_id(selector, strlen(selector), id) && !strcmp(id, B));
    assert(!reply_parse_id(form, strlen(form), id));
}
static void lifecycle(void)
{
    reply_state_t s = {0};
    reply_prompt_t p;
    assert(parse(JSON_HEAD "Choose" OPTS, &p));
    int answer;
    assert(reply_poll(&s, A, &answer, 1) == 404);
    assert(reply_put(&s, &p, 1) == 200);
    uint64_t version = s.version;
    assert(reply_poll(&s, A, &answer, 14999) == 200 && answer == -1);
    assert(reply_choose(&s, A, version, 2, 15001) == false);
    assert(reply_choose(&s, A, version, 1, 15001));
    assert(!reply_choose(&s, A, version, 0, 15002));
    assert(reply_put(&s, &p, 15003) == 200);
    assert(reply_poll(&s, A, &answer, 15004) == 200 && answer == 1);
    strcpy(p.title, "Changed");
    assert(reply_put(&s, &p, 15005) == 409);
    strcpy(p.id, B);
    assert(reply_put(&s, &p, 15006) == 200);
    assert(!reply_choose(&s, A, version, 0, 15007));
    assert(reply_poll(&s, B, &answer, 15007) == 200 && answer == -1);
    assert(reply_poll(&s, A, &answer, 15007) == 200 && answer == 1);
    assert(reply_drop(&s, A, 15008) == 200);
    assert(reply_poll(&s, B, &answer, 15009) == 200 && answer == -1);
    version = s.version;
    /* Wrong-ID polling/clearing never extends the visible lease. */
    assert(reply_poll(&s, A, &answer, 30008) == 404);
    assert(!reply_choose(&s, B, version, 1, 30009));
    assert(!*s.prompt.id && reply_poll(&s, B, &answer, 30009) == 404);
    assert(reply_put(&s, &p, 30010) == 200 && !reply_choose(&s, B, version, 1, 30010));
    assert(reply_drop(&s, B, 30011) == 200 && reply_drop(&s, B, 30012) == 404);
}
static reply_prompt_t question(unsigned n)
{
    reply_prompt_t p = {.options = {"yes", "no"}, .count = 2};
    snprintf(p.id, sizeof(p.id), "%08x-1234-5678-abcd-ef0123456789", n);
    snprintf(p.title, sizeof(p.title), "Workflow %u: continue?", n);
    return p;
}

static void competition(void)
{
    reply_state_t s = {0};
    reply_prompt_t p[REPLY_QUEUE_CAPACITY + 1];
    for (unsigned i = 0; i <= REPLY_QUEUE_CAPACITY; ++i) p[i] = question(REPLY_QUEUE_CAPACITY - i);
    assert(reply_put(&s, &p[0], 0) == 200);
    uint64_t touch = s.version;
    for (unsigned i = 1; i < REPLY_QUEUE_CAPACITY; ++i) assert(reply_put(&s, &p[i], 0) == 200);
    assert(reply_pending_count(&s) == REPLY_QUEUE_CAPACITY - 1);
    /* Full affects only new ids; a retry never moves its slot or replaces its payload. */
    assert(reply_put(&s, &p[REPLY_QUEUE_CAPACITY], 1) == 429);
    assert(reply_drop(&s, p[REPLY_QUEUE_CAPACITY].id, 1) == 404);
    assert(reply_put(&s, &p[1], 1) == 200);
    reply_prompt_t changed = p[1];
    strcpy(changed.options[1], "later");
    assert(reply_put(&s, &changed, 1) == 409);
    changed = p[1];
    changed.count = 3;
    strcpy(changed.options[2], "later");
    assert(reply_put(&s, &changed, 1) == 409);
    assert(reply_put(&s, &p[REPLY_QUEUE_CAPACITY], 2) == 429);
    /* Cancel a waiter, not the front. Retry the previously rejected form at the tail. */
    assert(reply_drop(&s, p[2].id, 3) == 200);
    assert(reply_drop(&s, p[2].id, 3) == 404);
    assert(reply_pending_count(&s) == REPLY_QUEUE_CAPACITY - 2);
    assert(reply_put(&s, &p[REPLY_QUEUE_CAPACITY], 4) == 200);
    assert(!reply_choose(&s, p[1].id, touch, 0, 5));
    assert(reply_choose(&s, p[0].id, touch, 1, 5)); /* Original press still valid. */
    int answer;
    for (unsigned i = 1; i <= REPLY_QUEUE_CAPACITY; ++i) {
        if (i == 2) continue;
        assert(reply_poll(&s, p[i].id, &answer, 6) == 200 && answer == -1);
    }
    assert(reply_poll(&s, p[0].id, &answer, 6) == 200 && answer == 1);
    for (unsigned i = 0; i <= REPLY_QUEUE_CAPACITY; ++i) {
        if (i == 2) continue;
        assert(!strcmp(s.prompt.id, p[i].id) && !strcmp(s.prompt.title, p[i].title));
        assert(s.prompt.count == 2 && !strcmp(s.prompt.options[1], "no"));
        assert(reply_poll(&s, p[i].id, &answer, 7) == 200 && answer == (i ? -1 : 1));
        assert(reply_drop(&s, p[i].id, 7) == 200);
    }
    assert(!*s.prompt.id && reply_pending_count(&s) == 0);
}

static void independent_leases(void)
{
    reply_state_t s = {0};
    reply_prompt_t a = question(1), b = question(2), c = question(3), d = question(4);
    int answer;
    assert(reply_put(&s, &a, 0) == 200 && reply_put(&s, &b, 0) == 200);
    assert(reply_put(&s, &c, 1) == 200 && reply_put(&s, &d, 1) == 200);
    uint64_t touch = s.version;
    assert(reply_put(&s, &c, 1000) == 200); /* Renew C without moving it behind D. */
    strcpy(b.title, "Conflicting question");
    assert(reply_put(&s, &b, REPLY_LEASE_MS - 1) == 409);
    assert(reply_poll(&s, d.id, &answer, REPLY_LEASE_MS - 1) == 200 && answer == -1);
    /* A and B expire together. B's rejected PUT didn't renew it. */
    assert(!reply_choose(&s, a.id, touch, 1, REPLY_LEASE_MS));
    assert(reply_poll(&s, b.id, &answer, REPLY_LEASE_MS) == 404);
    assert(!strcmp(s.prompt.id, c.id) && reply_pending_count(&s) == 1);
    /* C retained its original lease deadline across promotion. */
    reply_expire(&s, REPLY_LEASE_MS + 1000);
    assert(!strcmp(s.prompt.id, d.id) && reply_pending_count(&s) == 0);
    assert(!reply_choose(&s, d.id, touch, 1, REPLY_LEASE_MS + 1000));
    touch = s.version;
    assert(reply_put(&s, &a, REPLY_LEASE_MS + 1001) == 200);
    assert(reply_poll(&s, d.id, &answer, 2 * REPLY_LEASE_MS - 2) == 200 && answer == -1);
    reply_expire(&s, 2 * REPLY_LEASE_MS + 1001);
    assert(reply_pending_count(&s) == 0);
    assert(reply_choose(&s, d.id, touch, 1, 2 * REPLY_LEASE_MS + 1001));
}

static void working_flows(void)
{
    activity_t a = {0};
    const char start[] = A " working 研发 A";
    const char other[] = B " working Build";
    const char stop[] = A " idle 研发 A";
    assert(activity_put(&a, start, sizeof(start)-1, 0) == 200);
    unsigned revision = a.revision;
    assert(activity_put(&a, start, sizeof(start)-1, 1000) == 200 && a.revision == revision);
    assert(activity_put(&a, other, sizeof(other)-1, 5000) == 200);
    const char *bad[] = {A " working", A " working ", A " Working x", A "  idle x",
                         A " working \xc0\x80", A " idle \xed\xa0\x80", A " working \xe4\xb8",
                         A " working abc\n",
                         A " working " "12345678901234567890123456789012345678901234567890"
                         "123456789012345678901234567890123456789012345678901234567890"
                         "123456789012345678901234567890"};
    for (size_t i=0; i<sizeof(bad)/sizeof(*bad); ++i)
        assert(activity_put(&a, bad[i], strlen(bad[i]), 15500) == 400);
    assert(activity_put(&a, start, sizeof(start), 15500) == 400); /* embedded/trailing NUL */
    activity_expire(&a, 16000);
    assert(a.count == 1 && !strcmp(a.flows[0].id, B));
    assert(activity_put(&a, stop, sizeof(stop)-1, 16001) == 200 && a.count == 1);
    assert(activity_put(&a, start, sizeof(start)-1, 16002) == 200 && a.count == 2);
    assert(activity_put(&a, stop, sizeof(stop)-1, 16003) == 200 && a.count == 1);
    activity_expire(&a, 20000);
    assert(a.count == 0);
    char cmd[] = A " working 12345678901234567890123456789012";
    for (unsigned i=0; i<=FLOW_MAX; ++i) {
        cmd[0] = '0'+i;
        assert(activity_put(&a, cmd, sizeof(cmd)-1, 20001) == (i < FLOW_MAX ? 200 : 409));
    }
    cmd[0] = '0';
    assert(activity_put(&a, cmd, sizeof(cmd)-1, 20100) == 200 && a.count == FLOW_MAX);
}

static void completion_notices(void)
{
    activity_t a = {0};
    const char first[] = A " working 甲", second[] = B " working 乙";
    const char done_a[] = A " done 甲", done_b[] = B " done 乙";
    const char cancel_b[] = B " idle 乙";
    assert(activity_put(&a, done_a, sizeof(done_a)-1, 100) == 200 && !a.completed_count);
    assert(activity_put(&a, first, sizeof(first)-1, 110) == 200);
    assert(activity_put(&a, second, sizeof(second)-1, 120) == 200);
    assert(activity_put(&a, cancel_b, sizeof(cancel_b)-1, 130) == 200 && !a.completed_count);
    assert(activity_put(&a, second, sizeof(second)-1, 140) == 200);
    assert(activity_put(&a, done_a, sizeof(done_a)-1, 150) == 200 && a.count == 1);
    assert(activity_put(&a, done_a, sizeof(done_a)-1, 160) == 200 && a.completed_count == 1);
    assert(activity_put(&a, done_b, sizeof(done_b)-1, 170) == 200 && a.count == 0);
    assert(!activity_tick_completion(&a, 10000, false) && a.completed_count == 2 && !a.completion_until);
    assert(!activity_tick_completion(&a, 11000, true) && !strcmp(a.completions[0].label, "甲"));
    assert(!activity_tick_completion(&a, 14999, true));
    assert(activity_tick_completion(&a, 15000, true) && !strcmp(a.completions[0].label, "乙"));
    assert(activity_tick_completion(&a, 19000, true) && !a.completed_count);
}

int main(void)
{
    wire(); lifecycle(); competition(); independent_leases();
    working_flows(); completion_notices();
    puts("PASS: question FIFO, cancellation, independent leases, touch and completion notices");
    return 0;
}
