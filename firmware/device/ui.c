#include "device.h"
#include "bsp/esp_mosaico.h"
#include "esp_timer.h"
#include "lvgl.h"
#include <inttypes.h>
#include <string.h>

extern const lv_font_t reply_han_font;
static const lv_font_t *const body_font = &reply_han_font;
uint64_t reply_now_ms(void) { return esp_timer_get_time() / 1000; }

/* Do not offer ambiguous boxes for unrenderable options. All input is validated
 * UTF-8; for unrepresented characters the host keeps the full form locally. */
static bool displayable(const char *s)
{
    while (*s) {
        uint32_t cp = reply_next_char(&s);
        lv_font_glyph_dsc_t g;
        if (!lv_font_get_glyph_dsc(body_font, &g, cp, 0) || g.is_placeholder) return false;
    }
    return true;
}
int device_put(reply_device_t *dev, const char *body, size_t len)
{
    reply_prompt_t p;
    if (!reply_parse(body, len, &p)) return 400;
    if (!bsp_display_lock(500)) return 503;
    bool ok = displayable(p.title);
    for (unsigned i = 0; ok && i < p.count; ++i) ok = displayable(p.options[i]);
    int status = ok ? reply_put(&dev->state, &p, reply_now_ms()) : 422;
    bsp_display_unlock();
    return status;
}
int device_read(reply_device_t *dev, const char *id, bool remove, int *index)
{
    if (!bsp_display_lock(500)) return 503;
    int status = remove ? reply_drop(&dev->state, id, reply_now_ms()) : reply_poll(&dev->state, id, index, reply_now_ms());
    bsp_display_unlock();
    return status;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_width(obj, lv_pct(100));
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(obj, body_font, 0);
    lv_label_set_text(obj, text);
    return obj;
}

typedef struct { reply_device_t *dev; unsigned index; } button_arg_t;
/* One physical screen. A version change destroys ALL controls (cancelling
 * outstanding presses), never re-labels live controls for another question. */
static button_arg_t button_args[REPLY_MAX_OPTIONS];
static void choose(lv_event_t *e)
{
    button_arg_t *arg = lv_event_get_user_data(e);
    reply_device_t *d = arg->dev;
    reply_choose(&d->state, d->shown_id, d->shown_version, arg->index, reply_now_ms());
}
static void draw(reply_device_t *d)
{
    lv_obj_t *screen = lv_screen_active();
    lv_indev_t *touch = bsp_display_get_input_dev();
    if (lv_indev_get_state(touch) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(touch);
    lv_obj_clean(screen);
    lv_obj_scroll_to_y(screen, 0, LV_ANIM_OFF);
    d->shown_version = d->state.version;
    memcpy(d->shown_id, d->state.prompt.id, sizeof(d->shown_id));
    const reply_prompt_t *p = &d->state.prompt;
    if (!*p->id) {
        label(screen, "OMP  /  Ready");
        label(screen, "Keep USB connected. A question will appear here when OMP needs a choice.");
        if (d->wireless_ready) {
            label(screen, "Optional Wi-Fi connection");
            label(screen, REPLY_SSID);
            label(screen, "Password (changes on restart):");
            label(screen, d->pass);
        }
        return;
    }
    if (d->state.index >= 0) {
        label(screen, "OMP  /  Choice recorded");
        label(screen, p->options[d->state.index]);
        label(screen, "Waiting for the host to clear this question.");
        return;
    }
    label(screen, "OMP  /  Tap one answer");
    label(screen, p->title);
    for (unsigned i = 0; i < p->count; i++) {
        lv_obj_t *btn = lv_button_create(screen);
        lv_obj_set_size(btn, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(btn, 52, 0);
        lv_obj_set_style_pad_all(btn, 12, 0);
        lv_obj_t *text = label(btn, p->options[i]);
        lv_label_set_text_fmt(text, "%u.  %s", i + 1, p->options[i]);
        button_args[i] = (button_arg_t){d, i};
        lv_obj_add_event_cb(btn, choose, LV_EVENT_CLICKED, &button_args[i]);
    }
}
static void refresh(lv_timer_t *timer)
{
    reply_device_t *dev = lv_timer_get_user_data(timer);
    reply_expire(&dev->state, reply_now_ms());
    if (dev->state.version != dev->shown_version) draw(dev);
}
esp_err_t reply_ui_start(reply_device_t *d)
{
    if (!bsp_display_start() || !bsp_display_get_input_dev() || !bsp_display_lock(-1)) return ESP_FAIL;
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(screen, 24, 0);
    lv_obj_set_style_pad_row(screen, 12, 0);
    lv_obj_set_scroll_dir(screen, LV_DIR_VER);
    draw(d);
    lv_timer_t *timer = lv_timer_create(refresh, 100, d);
    bsp_display_unlock();
    return timer ? ESP_OK : ESP_ERR_NO_MEM;
}
