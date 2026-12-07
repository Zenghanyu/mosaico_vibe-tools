#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* AT24C02 V1 identification block, per the pinned module manager. A cached
 * manager snapshot can outlive a quick module swap. Check the actual bytes
 * before every new output frame, not just whether address 0x51 ACKs. */
enum { RIGHT_DESC_BYTES = 0x36 };
static inline bool right_identity_matches(const uint8_t raw[RIGHT_DESC_BYTES], uint8_t type,
                                          uint16_t verified_crc, uint32_t serial)
{
    if (memcmp(raw, "ESP", 3) || raw[3] != type ||
        raw[0x10] != (uint8_t)serial || raw[0x11] != (uint8_t)(serial >> 8) ||
        raw[0x12] != (uint8_t)(serial >> 16) || raw[0x13] != (uint8_t)(serial >> 24) ||
        raw[0x34] != (uint8_t)verified_crc || raw[0x35] != (uint8_t)(verified_crc >> 8)) return false;
    uint16_t crc = UINT16_MAX;
    for (int i = 0; i < 0x34; ++i) {
        crc ^= raw[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (crc & 1 ? 0xa001 : 0);
    }
    return crc == verified_crc;
}
