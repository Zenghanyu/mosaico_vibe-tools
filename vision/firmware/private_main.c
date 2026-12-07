#include "private_camera.h"
#include "alerts.h"
#include "mosaico_module_mgr.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "iris_ota_support.h"
#include "nvs_flash.h"

#if !CONFIG_ESP_COREDUMP_ENABLE_TO_NONE || CONFIG_ESP_IRIS_TRANSPORT_TCP || CONFIG_USJ_ENABLE_USB_SERIAL_JTAG || !CONFIG_OMP_PRIVATE_CAMERA || !CONFIG_ESP_IRIS_DATA_LINK
#error "Unsafe private camera configuration"
#endif
static reply_device_t device;
void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    iris_ota_support_start();
    /* Both modules use this boot-lifetime manager; release individual slot
     * leases without tearing down discovery for the other slot. */
    ESP_ERROR_CHECK(mosaico_module_mgr_init(NULL));
    if (reply_ui_start(&device) != ESP_OK || reply_rpc_start(&device) != ESP_OK || pc_start(&device) != ESP_OK) {
        ESP_LOGE("reply", "Private camera application unavailable");
        return;
    }
    reply_alert_start();
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_mark_healthy());
}
