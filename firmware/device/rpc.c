#include "device.h"
#include "esp_iris.h"
#include <stdio.h>

enum { OMP_SERVICE_ID = 0x4f4d, QUESTION = 1, ANSWER = 2, CLEAR = 3, ACTIVITY = 4, SURFACE = 5 };
static esp_err_t call(const esp_iris_rpc_request_t *req, uint8_t *response, size_t capacity, size_t *used, void *ctx)
{
    /* Never accept product commands via Iris TCP. Pairing HTTP is separate. */
    esp_iris_status_t link;
    if (esp_iris_get_status(&link) != ESP_OK || link.transport != ESP_IRIS_TRANSPORT_KIND_USB)
        return ESP_ERR_NOT_SUPPORTED;
    const char *data = (const char *)req->payload;
    char id[37];
    int status = 400, index = -1;
    if (req->method_id == QUESTION) status = device_put(ctx, data, req->payload_size);
    else if (req->method_id == ACTIVITY) status = device_activity(ctx, data, req->payload_size);
    else if (req->method_id == SURFACE) {
        if (!req->payload_size) {
            int n = device_surface((char *)response, capacity);
            if (n < 0 || (size_t)n >= capacity) return ESP_ERR_INVALID_SIZE;
            *used = (size_t)n;
            return ESP_OK;
        }
    }
    else if (reply_parse_id(data, req->payload_size, id))
        status = device_read(ctx, id, req->method_id == CLEAR, &index);
    int n = index >= 0 ? snprintf((char *)response, capacity, "{\"status\":%d,\"index\":%d}", status, index)
                       : snprintf((char *)response, capacity, "{\"status\":%d,\"index\":null}", status);
    if (n < 0 || (size_t)n >= capacity) return ESP_ERR_INVALID_SIZE;
    *used = (size_t)n;
    return ESP_OK;
}
esp_err_t reply_rpc_start(reply_device_t *dev)
{
    for (uint16_t m = QUESTION; m <= SURFACE; m++) {
        esp_err_t err = esp_iris_rpc_register(OMP_SERVICE_ID, m, call, dev);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}
