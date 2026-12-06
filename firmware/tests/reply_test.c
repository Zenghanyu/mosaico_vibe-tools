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
    assert(reply_drop(&s, A, 15008) == 404);
    assert(reply_poll(&s, B, &answer, 15009) == 200 && answer == -1);
    version = s.version;
    /* Wrong-ID polling/clearing never extends the visible lease. */
    assert(reply_poll(&s, A, &answer, 30008) == 404);
    assert(!reply_choose(&s, B, version, 1, 30009));
    assert(!*s.prompt.id && reply_poll(&s, B, &answer, 30009) == 404);
    assert(reply_put(&s, &p, 30010) == 200 && !reply_choose(&s, B, version, 1, 30010));
    assert(reply_drop(&s, B, 30011) == 200 && reply_drop(&s, B, 30012) == 404);
}
int main(void)
{
    wire(); lifecycle();
    puts("PASS: strict question/selector decoding and device-state lifecycle");
    return 0;
}
