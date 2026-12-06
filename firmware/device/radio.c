#include "device.h"
#include "bootloader_random.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include <string.h>

#define TAG "reply_ap"
esp_err_t reply_ap_start(reply_device_t *d)
{
    /* Enable a true entropy source BEFORE Wi-Fi/display initialization. No ADC,
     * radio or I2S owner is using it at this point in application startup. */
    static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    _Static_assert(sizeof(alphabet) == 33, "5 bits per character");
    uint8_t random[REPLY_PASS_LEN];
    bootloader_random_enable();
    esp_fill_random(random, sizeof(random));
    bootloader_random_disable();
    for (size_t i = 0; i < sizeof(random); i++) d->pass[i] = alphabet[random[i] & 31];
    d->pass[REPLY_PASS_LEN] = 0;

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE && err != ESP_OK) return err;
    if (!esp_netif_create_default_wifi_ap()) return ESP_ERR_NO_MEM;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "Wi-Fi");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "RAM configuration");
    wifi_config_t cfg = {.ap = {.ssid = REPLY_SSID, .ssid_len = sizeof(REPLY_SSID)-1,
                                .channel = 1, .authmode = WIFI_AUTH_WPA2_PSK, .max_connection = 1}};
    memcpy(cfg.ap.password, d->pass, REPLY_PASS_LEN);
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "AP mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &cfg), TAG, "AP configuration");
    return esp_wifi_start();
}
