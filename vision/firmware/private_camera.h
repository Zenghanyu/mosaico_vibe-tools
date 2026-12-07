#pragma once
#include "device.h"
/* LVGL owner: only a physical front-question gesture button calls consent().
 * Revoke before releasing the display lock on every front/answer transition.
 * No driver I/O under this lock. No implicit rearm after USB/lease loss. */
bool pc_consent(const char *question);
bool pc_armed(const char *question);
void pc_revoke(void);
esp_err_t pc_start(reply_device_t *device);
