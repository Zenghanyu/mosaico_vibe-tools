#pragma once
#include <stdbool.h>

/* Called once after display startup. No hardware access on the caller's task. */
void reply_alert_start(void);

/* Task context (including LVGL). Copies the visible unanswered UUID; pass
 * false, NULL on clear. Identical redraws are silent. Does not wait for I/O. */
void reply_alert_update(bool pending, const char *question_id);

/* Credential-free runtime status. Returned string literals live for one boot. */
const char *reply_alert_light_backend(void);
const char *reply_alert_audio_backend(void);
