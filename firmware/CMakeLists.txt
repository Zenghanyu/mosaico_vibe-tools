idf_component_register(
    SRCS "reply.c" "wire.c" "device/ui.c" "device/radio.c" "device/http.c"
        "device/rpc.c" "device/han.c" "device/main.c" "device/alerts.c" "device/screen.c"
        "device/right_led.c"
    EMBED_FILES "device/han.bin"
    PRIV_INCLUDE_DIRS "." "device"
    PRIV_REQUIRES esp-mosaico-bsp espressif__esp_codec_dev lvgl esp_iris esp_mosaico_app_recovery
        mosaico_module_mgr espressif__led_strip esp_driver_i2c
        esp_timer bootloader_support esp_http_server esp_wifi esp_netif esp_event mbedtls
        nvs_flash esp_hw_support log)
