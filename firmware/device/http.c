#include "device.h"
#include "esp_http_server.h"
#include "psa/crypto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static esp_err_t json(httpd_req_t *r, int code, const char *s)
{
    const char *status = code == 200 ? "200 OK" : code == 400 ? "400 Bad Request" :
        code == 404 ? "404 Not Found" : code == 409 ? "409 Conflict" : code == 413 ? "413 Payload Too Large" :
        code == 422 ? "422 Unprocessable Content" : code == 429 ? "429 Too Many Requests" : "503 Service Unavailable";
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_sendstr(r, s);
}
static bool query_id(httpd_req_t *r, const char *prefix, char id[37])
{
    char q[44];
    size_t n = strlen(prefix);
    if (httpd_req_get_url_query_str(r, q, sizeof(q)) != ESP_OK || strlen(q) != n + 36 || strncmp(q, prefix, n)) return false;
    memcpy(id, q + n, 37);
    return reply_uuid(id);
}
static esp_err_t pair(httpd_req_t *r)
{
    char nonce[37];
    if (!query_id(r, "nonce=", nonce)) return json(r, 400, "{}");
    reply_device_t *d = r->user_ctx;
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_type(&a, PSA_KEY_TYPE_HMAC);
    psa_algorithm_t alg = PSA_ALG_HMAC(PSA_ALG_SHA_256);
    psa_set_key_algorithm(&a, alg);
    psa_key_id_t key;
    if (psa_crypto_init() != PSA_SUCCESS || psa_import_key(&a, (uint8_t *)d->pass, REPLY_PASS_LEN, &key) != PSA_SUCCESS)
        return json(r, 503, "{}");
    uint8_t proof[32];
    size_t len = 0;
    psa_status_t ok = psa_mac_compute(key, alg, (uint8_t *)nonce, 36, proof, sizeof(proof), &len);
    psa_destroy_key(key);
    if (ok != PSA_SUCCESS || len != sizeof(proof)) return json(r, 503, "{}");
    static const char hex[] = "0123456789abcdef";
    char response[77] = "{\"proof\":\"";
    for (size_t i = 0; i < len; i++) {
        response[10 + i*2] = hex[proof[i] >> 4];
        response[11 + i*2] = hex[proof[i] & 15];
    }
    memcpy(response + 74, "\"}", 3);
    return json(r, 200, response);
}
static esp_err_t put_question(httpd_req_t *r)
{
    if (!r->content_len || r->content_len > REPLY_BODY_BYTES) {
        json(r, r->content_len ? 413 : 400, "{}");
        return ESP_FAIL; /* don't reuse a connection with an unread body */
    }
    char *body = malloc(r->content_len);
    if (!body) { json(r, 503, "{}"); return ESP_FAIL; }
    size_t pos = 0;
    while (pos < r->content_len) {
        int n = httpd_req_recv(r, body + pos, r->content_len - pos);
        if (n <= 0) { free(body); return ESP_FAIL; }
        pos += n;
    }
    int code = device_put(r->user_ctx, body, pos);
    free(body);
    return json(r, code, "{}");
}
static esp_err_t put_activity(httpd_req_t *r)
{
    char body[FLOW_BODY_BYTES];
    if (!r->content_len) return json(r, 400, "{}");
    if (r->content_len > sizeof(body)) { json(r, 413, "{}"); return ESP_FAIL; }
    size_t used = 0;
    while (used < r->content_len) {
        int n = httpd_req_recv(r, body + used, r->content_len - used);
        if (n <= 0) return ESP_FAIL;
        used += n;
    }
    return json(r, device_activity(r->user_ctx, body, used), "{}");
}
static esp_err_t get_or_delete(httpd_req_t *r)
{
    char id[37];
    if (!query_id(r, "id=", id)) return json(r, 400, "{}");
    bool remove = r->method == HTTP_DELETE;
    int index = -1;
    int code = device_read(r->user_ctx, id, remove, &index);
    if (code != 200 || remove) return json(r, code, "{}");
    if (index < 0) return json(r, 200, "{\"index\":null}");
    char response[24];
    snprintf(response, sizeof(response), "{\"index\":%d}", index);
    return json(r, 200, response);
}
esp_err_t reply_http_start(reply_device_t *d)
{
    const httpd_uri_t routes[] = {
        {.uri="/pair", .method=HTTP_GET, .handler=pair, .user_ctx=d},
        {.uri="/question", .method=HTTP_PUT, .handler=put_question, .user_ctx=d},
        {.uri="/activity", .method=HTTP_PUT, .handler=put_activity, .user_ctx=d},
        {.uri="/answer", .method=HTTP_GET, .handler=get_or_delete, .user_ctx=d},
        {.uri="/question", .method=HTTP_DELETE, .handler=get_or_delete, .user_ctx=d},
    };
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets = 2;
    cfg.lru_purge_enable = true;
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 2;
    httpd_handle_t server;
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) return err;
    for (size_t i = 0; i < sizeof(routes)/sizeof(*routes); ++i) {
        err = httpd_register_uri_handler(server, &routes[i]);
        if (err != ESP_OK) { httpd_stop(server); return err; }
    }
    return ESP_OK;
}
