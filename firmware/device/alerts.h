#pragma once
#include <stdbool.h>

/* Called once after display startup. No hardware access on the caller's task. */
void reply_alert_start(void);

/* Task context. The completed scene can request light, but never sound or haptics. */
void reply_alert_update(const char *question_id, bool completed);

/* Credential-free runtime status. Returned string literals live for one boot. */
const char *reply_alert_light_backend(void);
bool reply_alert_light_on(void);
const char *reply_alert_audio_backend(void);
