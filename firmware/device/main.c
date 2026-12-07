#include "device.h"
#include "alerts.h"
#include "bsp/esp_mosaico.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "iris_ota_support.h"
#include "nvs_flash.h"

static reply_device_t device;
void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init()); /* Never erase NVS as a recovery step. */
    iris_ota_support_start();
    esp_err_t ap = reply_ap_start(&device);
    if (reply_ui_start(&device) != ESP_OK || reply_rpc_start(&device) != ESP_OK) {
        ESP_LOGE("reply", "Display, touch or USB RPC unavailable; retained Recovery remains reachable");
        return;
    }
    reply_alert_start();
    ESP_ERROR_CHECK_WITHOUT_ABORT(reply_screen_start());
    if (ap == ESP_OK && reply_http_start(&device) == ESP_OK && bsp_display_lock(-1)) {
        device.wireless_ready = true;
        bsp_display_unlock();
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_mark_healthy());
}
