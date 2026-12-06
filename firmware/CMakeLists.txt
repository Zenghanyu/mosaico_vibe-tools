idf_component_register(
    SRCS "reply.c" "wire.c" "device/ui.c" "device/radio.c" "device/http.c"
        "device/rpc.c" "device/han.c" "device/main.c"
    EMBED_FILES "device/han.bin"
    PRIV_INCLUDE_DIRS "." "device"
    PRIV_REQUIRES esp-mosaico-bsp lvgl esp_iris esp_mosaico_app_recovery
        esp_timer bootloader_support esp_http_server esp_wifi esp_netif esp_event mbedtls
        nvs_flash esp_hw_support log)
