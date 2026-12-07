#include "right_led.h"
#include "right_identity.h"
#include "bsp/subboard.h"
#include "led_strip.h"
#include "mosaico_module_mgr.h"
#include "soc/soc_caps.h"

/* Single caller: alert worker in the normal camera-disabled image. The manager
 * owns standard slot-select and EEPROM discovery. Never claim the left slot.
 * We use only the LED subset of the pinned Interaction board wiring: its full
 * driver also initializes keys/PIR/ADC, and transmits a frame during close. */
#define RIGHT MOSAICO_MODULE_MGR_SLOT_RIGHT
enum { LED_COUNT = 6 };
static struct {
    i2c_master_dev_handle_t eeprom;
    mosaico_module_lease_t lease;
    led_strip_handle_t strip;
    uint32_t serial;
    uint16_t crc;
    bool lit;
} right;

bool right_led_start(void)
{
    const i2c_device_config_t cfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BSP_SUBBOARD_EEPROM_ADDR_RIGHT, .scl_speed_hz = 100000 };
    return mosaico_module_mgr_init(NULL) == ESP_OK &&
           i2c_master_bus_add_device(bsp_subboard_get_i2c_bus(), &cfg, &right.eeprom) == ESP_OK;
}

static bool valid_snapshot(const mosaico_module_mgr_info_t *info)
{
    return info->presence == MOSAICO_MODULE_PRESENCE_PRESENT && info->last_error == ESP_OK &&
           info->descriptor_state == MOSAICO_MODULE_DESCRIPTOR_VALID &&
           info->eeprom.board_type == MOSAICO_BOARD_TYPE_INTERACT;
}

static bool same_hardware(void)
{
    const uint8_t offset = 0;
    uint8_t raw[RIGHT_DESC_BYTES];
    return i2c_master_transmit_receive(right.eeprom, &offset, 1, raw, sizeof(raw), 50) == ESP_OK &&
           right_identity_matches(raw, MOSAICO_BOARD_TYPE_INTERACT, right.crc, right.serial);
}

static void detach(void)
{
    /* Never send clear to a removed or replaced device. Delete RMT without
     * transmitting, then give the manager its lease back. */
    if (right.strip) {
        if (led_strip_del(right.strip) != ESP_OK) return;
        right.strip = NULL;
    }
    if (right.lease.id && mosaico_module_mgr_release(&right.lease) == ESP_OK)
        right.lease = (mosaico_module_lease_t){0};
}

static bool open_strip(void)
{
    /* get_hw_config() in mosaico_module_interact: canonical WS2812 data is
     * GPIO15. Right-slot BSP mapping yields GPIO38, NOT audio or camera D1.
     * Refuse any other mapping for this hardware revision. */
    const gpio_num_t pin = bsp_subboard_map_gpio(BSP_SUBBOARD_SLOT_RIGHT, GPIO_NUM_15);
    if (pin != GPIO_NUM_38) return false;
    const led_strip_config_t strip = { .strip_gpio_num = pin, .max_leds = LED_COUNT,
        .led_model = LED_MODEL_WS2812, .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB };
    const led_strip_rmt_config_t rmt = { .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 10000000,
        .mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL };
    return led_strip_new_rmt_device(&strip, &rmt, &right.strip) == ESP_OK;
}

const char *right_led_sync(bool pending)
{
    mosaico_module_mgr_info_t info;
    if (mosaico_module_mgr_get_info(RIGHT, &info) != ESP_OK || !valid_snapshot(&info)) {
        detach();
        return "screen";
    }
    if (right.lease.id && (info.owner_state != MOSAICO_MODULE_OWNER_CLAIMED ||
        info.eeprom.serial_number != right.serial || info.eeprom.desc_crc16 != right.crc)) {
        detach();
        return "screen";
    }
    if (!right.lease.id) {
        const mosaico_module_mgr_claim_config_t claim = { .slot = RIGHT, .expected_type = MOSAICO_BOARD_TYPE_INTERACT };
        /* Nonblocking, no ALLOW_INVALID and no control-GPIO reuse. */
        if (mosaico_module_mgr_claim(&claim, &right.lease) != ESP_OK) return "screen";
        right.serial = info.eeprom.serial_number;
        right.crc = info.eeprom.desc_crc16;
    }
    if (!same_hardware()) {
        detach();
        (void)mosaico_module_mgr_request_rescan(RIGHT);
        return "screen";
    }
    bool fresh = !right.strip;
    if (fresh && !open_strip()) goto fail;
    if (fresh || right.lit != pending) {
        /* A new handle also has to send an actual OFF frame if idle. */
        for (int i = 0; i < LED_COUNT; ++i)
            if (led_strip_set_pixel(right.strip, i, pending ? 12 : 0, pending ? 5 : 0, 0) != ESP_OK) goto fail;
        if (!same_hardware() || led_strip_refresh(right.strip) != ESP_OK) goto fail;
        right.lit = pending;
    }
    return "interaction-right";
fail:
    detach();
    return "screen";
}
