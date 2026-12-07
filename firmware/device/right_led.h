#pragma once
#include <stdbool.h>

/* Single alert worker only. Initialization uses BSP EEPROM discovery, not a
 * camera driver. Sync may do I2C/RMT I/O; return a stable diagnostic literal. */
bool right_led_start(void);
const char *right_led_sync(bool pending);
