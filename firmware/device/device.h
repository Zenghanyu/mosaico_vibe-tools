#pragma once
#include "reply.h"
#include "activity.h"
#include "esp_err.h"

#define REPLY_SSID "OMP-Mosaico"
#define REPLY_PASS_LEN 16
/* Lifetime is one boot. All access to state from workers takes BSP's LVGL
 * lock. HTTP writes/network waits do not hold that lock. */
typedef struct {
    reply_state_t state;
    activity_t activity;
    char pass[REPLY_PASS_LEN + 1];
    bool wireless_ready;
    uint64_t shown_version;
    char shown_id[37];
} reply_device_t;

uint64_t reply_now_ms(void);
esp_err_t reply_ui_start(reply_device_t *dev);
int device_put(reply_device_t *dev, const char *body, size_t len);
int device_read(reply_device_t *dev, const char *id, bool remove, int *index);
int device_activity(reply_device_t *dev, const char *body, size_t len);
int device_surface(char *out, size_t capacity);
/* Caller holds the display lock and has authorized the current question. */
int device_scroll_question(bool down);
bool device_capture_allowed(void); /* LVGL lock must be held */
esp_err_t reply_screen_start(void);
esp_err_t reply_rpc_start(reply_device_t *dev);
esp_err_t reply_ap_start(reply_device_t *dev);
esp_err_t reply_http_start(reply_device_t *dev);
