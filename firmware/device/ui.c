#include "device.h"
#include "bsp/esp_mosaico.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "alerts.h"
#include "cat_art.h"
#include <stdio.h>
#if CONFIG_OMP_PRIVATE_CAMERA
#include "private_camera.h"
#endif
#include <string.h>

extern const lv_font_t reply_han_font;
static const lv_font_t *const body_font = &reply_han_font;
uint64_t reply_now_ms(void) { return esp_timer_get_time() / 1000; }

/* Only the displayed front generation owns consent, even between UI ticks. */
static void front_changed(reply_device_t *d, uint64_t before)
{
#if CONFIG_OMP_PRIVATE_CAMERA
    if (d->state.version != before) pc_revoke();
#else
    (void)d; (void)before;
#endif
}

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
    uint64_t before = dev->state.version;
    int status = ok ? reply_put(&dev->state, &p, reply_now_ms()) : 422;
    front_changed(dev, before);
    bsp_display_unlock();
    return status;
}
int device_read(reply_device_t *dev, const char *id, bool remove, int *index)
{
    if (!bsp_display_lock(500)) return 503;
    uint64_t before = dev->state.version;
    int status = remove ? reply_drop(&dev->state, id, reply_now_ms()) : reply_poll(&dev->state, id, index, reply_now_ms());
    front_changed(dev, before);
    bsp_display_unlock();
    return status;
}
/* activity_put can expire leases between display ticks as well. */
static uint64_t expiry_cue_until;
static void notice_expiry(const activity_t *a, uint64_t now)
{
    for (unsigned i = 0; i < a->count; ++i) {
        if (now - a->flows[i].seen >= REPLY_LEASE_MS) {
            expiry_cue_until = now + 1800;
            break;
        }
    }
}
int device_activity(reply_device_t *dev, const char *body, size_t len)
{
    if (!bsp_display_lock(500)) return 503;
    uint64_t now = reply_now_ms();
    notice_expiry(&dev->activity, now);
    int code = activity_put(&dev->activity, body, len, now);
    bsp_display_unlock();
    return code;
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
    uint64_t before = d->state.version;
    reply_choose(&d->state, d->shown_id, d->shown_version, arg->index, reply_now_ms());
    front_changed(d, before);
}
/* All widget handles are owned by one active screen, under the BSP lock.
 * Only draw() replaces controls; heartbeats, queue count and animation are
 * in-place updates and cannot cancel a press or reset question scroll. */
typedef enum { IDLE, WORK, ASK, DONE, WIFI } scene_t;
static scene_t scene;
enum { INK = 0x493c38, MUTED = 0x645e54, AMBER = 0x975125, WIDTH = 416,
       TAP_MS = 650, LATE_MS = 10000, PAGE_MS = 4000 };
static const lv_font_t *const small = &lv_font_source_han_sans_sc_16_cjk;
static lv_obj_t *heading, *count_label, *expiry_label;
static lv_obj_t *question_viewport;
typedef struct {
    lv_obj_t *group, *name, *suffix;
    bool late;
} worker_t;
static worker_t workers[2];
static lv_obj_t *work_cat;
static int work_pose;
static unsigned shown_active, shown_queue, shown_list, shown_page;
static bool setup, shown_wireless;
static uint64_t setup_since, page_since;
static void draw(reply_device_t *d);

/* Transparent containers, with no implicit padding, border or scroll axis. */
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    return o;
}
static lv_obj_t *line(lv_obj_t *parent, const char *s, int x, int y, int w, const lv_font_t *font)
{
    lv_obj_t *o = label(parent, s);
    lv_obj_set_style_text_font(o, font, 0);
    lv_obj_set_size(o, w, font->line_height);
    lv_obj_set_pos(o, x, y);
    lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
    return o;
}
static lv_obj_t *cat(lv_obj_t *parent, int pose, int size)
{
    lv_obj_t *o = lv_image_create(parent);
    lv_image_set_src(o, cat_bitmap(pose, size));
    lv_obj_set_size(o, size, size);
    lv_image_set_inner_align(o, LV_IMAGE_ALIGN_CENTER);
    return o;
}
static lv_obj_t *button(lv_obj_t *parent, const char *name, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(btn, 60, 0);
    lv_obj_set_style_radius(btn, 16, 0);
    lv_obj_set_style_pad_all(btn, 8, 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(0xae8565), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0xfff6e5), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0xe5c29e), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(btn, lv_color_hex(INK), 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_t *text = label(btn, name);
    lv_obj_center(text);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, arg);
    return text;
}
static lv_obj_t *tool_button(lv_obj_t *parent, const char *name, lv_event_cb_t cb,
                             void *arg, int x, int y, int w)
{
    lv_obj_t *text = button(parent, name, cb, arg);
    lv_obj_set_style_text_font(text, small, 0);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *btn = lv_obj_get_parent(text);
    lv_obj_set_style_min_height(btn, 46, 0);
    lv_obj_set_size(btn, w, 46);
    lv_obj_set_pos(btn, x, y);
    return text;
}
static void toggle_setup(lv_event_t *e)
{
    reply_device_t *d = lv_event_get_user_data(e);
    if (!*d->state.prompt.id) {
        setup = !setup;
        setup_since = reply_now_ms();
        draw(d);
    }
}
bool device_capture_allowed(void) { return heading && !setup; }

#if CONFIG_OMP_PRIVATE_CAMERA
static lv_obj_t *camera_label;
static bool armed;
/* Remember the offered question even after manual off or USB disconnect.
 * A redraw/heartbeat must never silently re-arm that same question. */
static char offered_id[37];
static void update_camera_label(void)
{
    lv_label_set_text_static(camera_label, armed ? "Camera: ON" : "Camera: OFF");
}
static void toggle_camera(lv_event_t *e)
{
    reply_device_t *d = lv_event_get_user_data(e);
    uint64_t before = d->state.version;
    reply_expire(&d->state, reply_now_ms());
    front_changed(d, before);
    if (d->state.index >= 0 || d->state.version != d->shown_version ||
        !*d->shown_id || strcmp(d->shown_id, d->state.prompt.id)) return;
    if (pc_armed(d->shown_id)) pc_revoke();
    else pc_consent(d->shown_id);
    armed = pc_armed(d->shown_id);
    update_camera_label();
}
#endif

/* The host decorates names as project-<six launch UUID hex digits>. Keep the
 * identity in a separate line so truncating the project never hides it. */
static bool split_name(char *name, const char **tag)
{
    size_t n = strlen(name);
    if (n <= 7 || name[n-7] != '-' || strspn(name+n-6, "0123456789abcdefABCDEF") != 6) return false;
    name[n-7] = 0;
    *tag = name+n-6;
    return true;
}
static void counts(const reply_device_t *d)
{
    shown_active = d->activity.count;
    shown_queue = reply_pending_count(&d->state);
    if (scene == IDLE || scene == WORK) lv_label_set_text_fmt(count_label, "%u", shown_active);
    else if (scene == ASK || scene == DONE) {
        if (shown_queue) lv_label_set_text_fmt(count_label, "+%u", shown_queue);
        else lv_label_set_text_static(count_label, "");
    }
}
static void draw_workers(lv_obj_t *screen)
{
    work_pose = CAT_WORK;
    work_cat = cat(screen, work_pose, 216);
    lv_obj_align(work_cat, LV_ALIGN_CENTER, 0, -20);
    for (unsigned j = 0; j < 2; ++j) {
        worker_t *w = &workers[j];
        w->group = box(screen, 0, 332, 200, 72);
        w->name = line(w->group, "", 0, 0, 200, body_font);
        w->suffix = line(w->group, "", 0, 44, 200, small);
        lv_obj_set_style_text_align(w->group, LV_TEXT_ALIGN_CENTER, 0);
    }
}
static void update_workers(const activity_t *a, uint64_t now, bool first)
{
    unsigned page = ((now-page_since) / PAGE_MS) % ((a->count+1)/2);
    bool changed = first || shown_page != page || shown_list != a->revision;
    shown_page = page;
    shown_list = a->revision;
    int pose = CAT_WORK;
    for (unsigned i = 0; i < a->count; ++i) {
        if (now-a->flows[i].seen < TAP_MS) { pose = CAT_TAP; break; }
    }
    if (pose != work_pose) {
        work_pose = pose;
        lv_image_set_src(work_cat, cat_bitmap(pose, 216));
    }
    for (unsigned j = 0; j < 2; ++j) {
        worker_t *w = &workers[j];
        unsigned i = 2*page+j;
        if (i >= a->count) {
            if (changed) lv_obj_add_flag(w->group, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const flow_t *f = &a->flows[i];
        uint64_t age = now-f->seen;
        if (!changed && w->late == (age >= LATE_MS)) continue;
        w->late = age >= LATE_MS;
        char name[sizeof(f->label)];
        strcpy(name, f->label);
        const char *tag = f->id;
        if (split_name(name, &tag) && strncmp(tag, f->id, 6)) {
            strcpy(name, f->label); /* Unadorned third-party name ending in hex. */
            tag = f->id;
        }
        lv_obj_remove_flag(w->group, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(w->group, (2*page+1 == a->count) ? 140 : 32+216*j);
        lv_label_set_text(w->name, name);
        char id[20];
        snprintf(id, sizeof(id), "#%.6s", tag);
        for (unsigned k = 0; k < a->count; ++k) {
            if (k != i && !strncmp(f->id, a->flows[k].id, 6)) {
                snprintf(id, sizeof(id), "#%.6s/%u", tag, i+1);
                break;
            }
        }
        lv_label_set_text_fmt(w->suffix, "%s%s", id, w->late ? "  ! 10s+" : "");
        lv_obj_set_style_text_color(w->suffix, lv_color_hex(w->late ? AMBER : MUTED), 0);
    }
}
static bool fits(const char *s, int width)
{
    lv_point_t size;
    lv_text_get_size(&size, s, body_font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x <= width && size.y <= body_font->line_height;
}

int device_scroll_question(bool down)
{
    lv_obj_t *body = question_viewport;
    if (!body) return -1;
    lv_obj_update_layout(body);
    int y = lv_obj_get_scroll_y(body);
    if (lv_indev_get_state(bsp_display_get_input_dev()) == LV_INDEV_STATE_PRESSED) return LV_MAX(0, y);
    int end = LV_MAX(0, y + lv_obj_get_scroll_bottom(body));
    int step = lv_obj_get_content_height(body) * 2 / 3;
    int next = LV_CLAMP(0, y + (down ? step : -step), end);
    if (next != y) lv_obj_scroll_to_y(body, next, LV_ANIM_OFF);
    return next;
}

static void draw_prompt(lv_obj_t *screen, lv_obj_t *header, reply_device_t *d, bool pending)
{
    const reply_prompt_t *p = &d->state.prompt;
    const char *title = p->title;
    char name[FLOW_LABEL_BYTES+1] = "";
    const char *tag = NULL;
    const char *end = *title == '[' ? strstr(title, "] ") : NULL;
    if (end && end-title > 1 && end-title-1 <= FLOW_LABEL_BYTES && end[2]) {
        memcpy(name, title+1, end-title-1);
        if (split_name(name, &tag)) title = end+2;
        else name[0] = 0; /* Not a host decoration: show the full literal question. */
    }
    char options[REPLY_MAX_OPTIONS][REPLY_OPTION_BYTES+8];
    bool binary = pending && p->count == 2;
    for (unsigned i = 0; i < p->count; ++i) {
        snprintf(options[i], sizeof(options[i]), "%u  %s", i+1, p->options[i]);
        binary = binary && fits(options[i], 180);
    }
    bool hero = binary && fits(title, WIDTH-12);
    if (!hero && pending) {
        lv_obj_t *icon = cat(header, CAT_ASK, 60);
        lv_obj_set_pos(icon, 0, 0);
    }
    if (name[0]) {
        int x = pending && !hero ? 62 : pending ? 82 : 110;
        if (pending && !hero) lv_obj_add_flag(heading, LV_OBJ_FLAG_HIDDEN);
        line(header, name, x, 8, 320-x, body_font);
        lv_obj_t *id = line(header, "", 320, 0, 96, small);
        lv_label_set_text_fmt(id, "#%s", tag);
        lv_obj_set_style_text_align(id, LV_TEXT_ALIGN_RIGHT, 0);
    } else if (pending && !hero) lv_obj_set_x(heading, 70);

    int bottom = 452;
#if CONFIG_OMP_PRIVATE_CAMERA
    if (pending) {
        bottom = 399;
        if (strcmp(offered_id, d->shown_id) != 0) {
            memcpy(offered_id, d->shown_id, sizeof(offered_id));
            pc_consent(d->shown_id);
        }
        armed = pc_armed(d->shown_id);
        camera_label = tool_button(screen, "", toggle_camera, d, 174, 408, 132);
        update_camera_label();
    }
#endif
    /* Only the body scrolls. Queue, heartbeat and consent updates preserve it. */
    lv_obj_t *body = box(screen, 32, 91, WIDTH, bottom-91);
    if (pending) question_viewport = body;
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(body, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(body, lv_color_hex(0xae8565), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(body, 8, 0);
    lv_obj_set_style_pad_row(body, 10, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    if (hero) cat(body, CAT_ASK, bottom-91-134);
    if (pending) label(body, title);
    else { label(body, p->options[d->state.index]); return; }
    lv_obj_t *choices = body;
    if (binary) {
        choices = box(body, 0, 0, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(choices, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(choices, 8, 0);
    }
    for (unsigned i = 0; i < p->count; ++i) {
        button_args[i] = (button_arg_t){d, i};
        lv_obj_t *text = button(choices, options[i], choose, &button_args[i]);
        if (binary) {
            lv_obj_set_width(lv_obj_get_parent(text), 200);
            lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
        }
    }
}
static void draw(reply_device_t *d)
{
    lv_obj_t *screen = lv_screen_active();
    lv_indev_t *touch = bsp_display_get_input_dev();
    if (lv_indev_get_state(touch) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(touch);
    lv_obj_clean(screen);
    count_label = expiry_label = NULL;
    question_viewport = NULL;
#if CONFIG_OMP_PRIVATE_CAMERA
    camera_label = NULL;
#endif
    d->shown_version = d->state.version;
    memcpy(d->shown_id, d->state.prompt.id, sizeof(d->shown_id));
    shown_wireless = d->wireless_ready;
    const reply_prompt_t *p = &d->state.prompt;
    bool pending = *p->id && d->state.index < 0;
    if (*p->id) setup = false;
    scene = pending ? ASK : *p->id ? DONE : setup ? WIFI : d->activity.count ? WORK : IDLE;
    lv_obj_set_style_bg_color(screen, lv_color_hex(scene == WORK ? 0xe1eee1 :
                              scene == ASK || scene == DONE ? 0xffe6c5 : 0xeee8f1), 0);
    lv_obj_t *header = box(screen, 32, 20, WIDTH, 68);
    const char *title = scene == WORK ? "开工" : scene == ASK ? "等你" : scene == DONE ? "已选择" :
                        scene == WIFI ? "Wi-Fi" : "待命";
    heading = line(header, title, 0, 8, 200, body_font);
    count_label = line(header, "", 350, scene == ASK || scene == DONE ? 28 : 8, 66,
                       scene == ASK || scene == DONE ? small : body_font);
    lv_obj_set_style_text_align(count_label, LV_TEXT_ALIGN_RIGHT, 0);
    counts(d);
    reply_alert_update(pending, pending ? p->id : NULL);
    if (*p->id) draw_prompt(screen, header, d, pending);
    else if (setup) {
        line(screen, REPLY_SSID, 42, 142, 396, body_font);
        line(screen, "Password", 42, 219, 396, small);
        lv_obj_t *password = label(screen, d->pass);
        lv_obj_set_width(password, 396);
        lv_obj_set_pos(password, 42, 249);
        tool_button(screen, "Back", toggle_setup, d, 174, 408, 132);
    } else {
        page_since = reply_now_ms();
        if (scene == WORK) {
            draw_workers(screen);
            update_workers(&d->activity, page_since, true);
        } else lv_obj_center(cat(screen, CAT_IDLE, 252));
        expiry_label = line(header, "已过期", 136, 8, 112, body_font);
        lv_obj_set_style_text_color(expiry_label, lv_color_hex(AMBER), 0);
        if (page_since >= expiry_cue_until) lv_obj_add_flag(expiry_label, LV_OBJ_FLAG_HIDDEN);
        if (shown_wireless) tool_button(screen, "Wi-Fi", toggle_setup, d, 174, 408, 132);
    }
}
static void refresh(lv_timer_t *timer)
{
    reply_device_t *d = lv_timer_get_user_data(timer);
    uint64_t now = reply_now_ms(), before = d->state.version;
    reply_expire(&d->state, now);
    front_changed(d, before);
    notice_expiry(&d->activity, now);
    activity_expire(&d->activity, now);
    bool timed_out = setup && now - setup_since >= 60000;
    if (timed_out) setup = false;
    if (timed_out || d->state.version != d->shown_version || (!*d->shown_id && !setup &&
        ((scene == WORK) != (d->activity.count != 0) || d->wireless_ready != shown_wireless))) {
        draw(d);
    } else {
        if (shown_active != d->activity.count || shown_queue != reply_pending_count(&d->state)) counts(d);
        if (scene == WORK) update_workers(&d->activity, now, false);
    }
    if (expiry_label) lv_obj_set_flag(expiry_label, LV_OBJ_FLAG_HIDDEN, now >= expiry_cue_until);
#if CONFIG_OMP_PRIVATE_CAMERA
    if (camera_label && armed != pc_armed(d->shown_id)) {
        armed = pc_armed(d->shown_id);
        update_camera_label();
    }
#endif
}

/* Report only the displayed scene, counts and visible heartbeat pose. Never
 * return label contents, IDs, Wi-Fi data or a client-selected property. */
int device_surface(char *out, size_t cap)
{
    if (!bsp_display_lock(500)) return snprintf(out, cap, "{\"status\":503}");
    const char *mode = scene == ASK ? "question" : scene == DONE ? "answered" :
                       (scene == WORK || (setup && shown_active)) ? "working" : "idle";
    bool tapping = scene == WORK && work_pose == CAT_TAP && lv_image_get_src(work_cat) != NULL;
    lv_font_glyph_dsc_t glyph;
    const lv_font_t *font = lv_obj_get_style_text_font(heading, LV_PART_MAIN);
    int px = lv_font_get_glyph_dsc(font, &glyph, 0x4e2d, 0) ? glyph.box_h : 0;
    int n = snprintf(out, cap, "{\"status\":200,\"screen\":\"%s\",\"active\":%u,\"queue\":%u,"
                     "\"font_px\":%d,\"phase\":%d,\"setup\":%s,\"alert_light\":\"%s\",\"alert_audio\":\"%s\"}",
                     mode, shown_active, shown_queue, px, (int)tapping,
                     setup ? "true" : "false", reply_alert_light_backend(), reply_alert_audio_backend());
    bsp_display_unlock();
    return n;
}
esp_err_t reply_ui_start(reply_device_t *d)
{
    if (!bsp_display_start() || !bsp_display_get_input_dev() || !bsp_display_lock(-1)) return ESP_FAIL;
    lv_obj_t *screen = lv_screen_active();
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(INK), 0);
    draw(d);
    lv_timer_t *timer = lv_timer_create(refresh, 100, d);
    bsp_display_unlock();
    return timer ? ESP_OK : ESP_ERR_NO_MEM;
}
