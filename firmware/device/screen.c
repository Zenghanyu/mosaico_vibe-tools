/* A USB screenshot is one real, full-screen LVGL repaint. Observe the same
 * draw buffer the panel driver is about to flush, BEFORE SPI byte swapping.
 * Never replace the flush callback or hold LVGL's lock across USB I/O. */
#include "device.h"
#include "bsp/esp_mosaico.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include <string.h>

enum { WIDTH = BSP_LCD_H_RES, HEIGHT = BSP_LCD_V_RES, STRIDE = 2*WIDTH,
       FRAME_BYTES = STRIDE*HEIGHT };
static StaticSemaphore_t ready_storage;
static SemaphoreHandle_t ready;
/* All three guarded by the BSP lock, including in the flush observer. */
static uint8_t *frame;
static int rows;
static bool collecting;

static void observe(lv_event_t *event)
{
    if (!collecting) return;
    lv_display_t *display = lv_event_get_target(event);
    lv_draw_buf_t *buf = lv_display_get_buf_active(display);
    const lv_area_t *a = lv_event_get_param(event);
    /* A full invalidation produces full-width strips in order (one strip
     * in full/direct mode). Fail closed if this display contract changes,
     * the local setup view opens, or the full repaint is interrupted. */
    if (device_capture_allowed() && a->x1 == 0 && a->x2 == WIDTH-1 &&
        a->y1 == rows && a->y2 >= rows && a->y2 < HEIGHT && buf &&
        buf->header.cf == LV_COLOR_FORMAT_RGB565 && buf->header.stride == STRIDE) {
        unsigned height = a->y2 - rows + 1;
        unsigned offset = lv_display_get_render_mode(display) == LV_DISPLAY_RENDER_MODE_PARTIAL ? 0 : rows;
        if (offset + height <= buf->header.h && (offset + height)*STRIDE <= buf->data_size) {
            memcpy(frame + rows*STRIDE, buf->data + offset*STRIDE, height*STRIDE);
            rows += height;
            if (rows < HEIGHT) return;
        }
    }
    collecting = false;
    xSemaphoreGive(ready);
}
static void end(void *ctx)
{
    (void)ctx;
    bsp_display_lock(-1);
    uint8_t *old = frame;
    frame = NULL;
    collecting = false;
    bsp_display_unlock();
    heap_caps_free(old);
}
static esp_err_t begin(const esp_iris_media_desc_t *requested, esp_iris_media_desc_t *actual,
                       uint32_t *size, void *ctx)
{
    (void)requested;
    esp_iris_status_t link;
    if (esp_iris_get_status(&link) != ESP_OK || link.transport != ESP_IRIS_TRANSPORT_KIND_USB)
        return ESP_ERR_NOT_SUPPORTED;
    if (!bsp_display_lock(250)) return ESP_ERR_TIMEOUT;
    if (frame || !device_capture_allowed()) { bsp_display_unlock(); return ESP_ERR_INVALID_STATE; }
    frame = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!frame) { bsp_display_unlock(); return ESP_ERR_NO_MEM; }
    xSemaphoreTake(ready, 0);
    rows = 0;
    collecting = true;
    lv_obj_invalidate(lv_screen_active());
    bsp_display_unlock();
    BaseType_t done = xSemaphoreTake(ready, pdMS_TO_TICKS(1500));
    bsp_display_lock(-1);
    bool complete = done == pdTRUE && frame && !collecting && rows == HEIGHT;
    bsp_display_unlock();
    if (!complete) { end(ctx); return ESP_ERR_INVALID_STATE; }
    *actual = (esp_iris_media_desc_t){.width=WIDTH, .height=HEIGHT, .stride=STRIDE,
                                      .format=ESP_IRIS_PIXEL_FORMAT_RGB565};
    *size = FRAME_BYTES;
    return ESP_OK;
}
static esp_err_t chunk(uint32_t offset, uint8_t *out, size_t capacity, size_t *used, void *ctx)
{
    (void)ctx;
    if (offset >= FRAME_BYTES || !capacity) return ESP_ERR_INVALID_SIZE;
    if (!bsp_display_lock(250)) return ESP_ERR_TIMEOUT;
    if (!frame || collecting || rows != HEIGHT) { bsp_display_unlock(); return ESP_ERR_INVALID_STATE; }
    *used = FRAME_BYTES-offset < capacity ? FRAME_BYTES-offset : capacity;
    memcpy(out, frame+offset, *used);
    bsp_display_unlock();
    return ESP_OK;
}
esp_err_t reply_screen_start(void)
{
    ready = xSemaphoreCreateBinaryStatic(&ready_storage);
    if (!ready) return ESP_ERR_NO_MEM;
    if (!bsp_display_lock(500)) return ESP_ERR_TIMEOUT;
    lv_display_add_event_cb(bsp_display_get(), observe, LV_EVENT_FLUSH_START, NULL);
    bsp_display_unlock();
    const esp_iris_screen_backend_t backend = {.begin=begin, .read=chunk, .end=end};
    return esp_iris_screen_register(&backend);
}
