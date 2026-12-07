#include "../device/right_identity.h"
#include <assert.h>

int main(void)
{
    /* Fixed valid Interaction descriptor header with serial 0x12345678. */
    uint8_t raw[RIGHT_DESC_BYTES] = { 'E','S','P',0x16, [0x10]=0x78,0x56,0x34,0x12,
                                      [0x34]=0xef,0x74 };
    assert(right_identity_matches(raw, 0x16, 0x74ef, 0x12345678));
    /* Same slot and address do not imply same module. */
    assert(!right_identity_matches(raw, 0x16, 0x74ef, 0x12345679));
    assert(!right_identity_matches(raw, 0x07, 0x74ef, 0x12345678));
    raw[0x04] ^= 1; /* corruption, unchanged stored CRC/serial */
    assert(!right_identity_matches(raw, 0x16, 0x74ef, 0x12345678));
    memset(raw, 0xff, sizeof(raw));
    assert(!right_identity_matches(raw, 0x16, 0xffff, UINT32_MAX));
    return 0;
}
