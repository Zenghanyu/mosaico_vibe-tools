#include "alerts.h"
#include "right_led.h"
#include "reply.h"
#include "bsp/esp_mosaico.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <string.h>

static const char *const TAG = "reply_alert";
/* The alert worker is the only owner of speaker and motor output. */
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t worker;
static char visible[sizeof(((reply_prompt_t *)0)->id)];
static bool completion_visible;
static uint32_t generation;
static _Atomic(const char *) light = "screen";
static atomic_bool light_on;
static _Atomic(const char *) audio = "untested";

const char *reply_alert_light_backend(void) { return atomic_load(&light); }
bool reply_alert_light_on(void) { return atomic_load(&light_on); }
const char *reply_alert_audio_backend(void) { return atomic_load(&audio); }

void reply_alert_update(const char *id, bool completed)
{
    /* A bounded copy, no queue backlog or pointer into LVGL's mutable state. */
    const size_t len = id ? strnlen(id, sizeof(visible)) : 0;
    if (len != sizeof(visible) - 1) id = "";
    TaskHandle_t wake = NULL;
    portENTER_CRITICAL(&lock);
    if (strcmp(visible, id) != 0) {
        memcpy(visible, id, id[0] ? sizeof(visible) : 1);
        ++generation;
        wake = worker;
    }
    if (completion_visible != completed) {
        completion_visible = completed;
        wake = worker;
    }
    portEXIT_CRITICAL(&lock);
    if (wake) xTaskNotifyGive(wake);
}

static bool still_visible(uint32_t expected)
{
    portENTER_CRITICAL(&lock);
    bool match = expected == generation;
    portEXIT_CRITICAL(&lock);
    return match;
}

static esp_codec_dev_handle_t init_speaker(void)
{
    /* BSP example's speaker-only routing: don't take the right connector's
     * GPIO40 (mic DIN). No raw pin number or microphone initialization. */
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(BSP_AUDIO_DEFAULT_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(16, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = BSP_AUDIO_I2S_MCLK, .bclk = BSP_AUDIO_I2S_SCLK,
                      .ws = BSP_AUDIO_I2S_LRCLK, .dout = BSP_AUDIO_I2S_SDOUT, .din = GPIO_NUM_NC },
    };
    if (bsp_audio_init(&cfg) != ESP_OK) return NULL;
    return bsp_audio_codec_speaker_init();
}

/* One notification per question: two soft-edged notes separated by silence. */
static bool chime(esp_codec_dev_handle_t speaker, uint32_t expected)
{
    enum { RATE = BSP_AUDIO_DEFAULT_SAMPLE_RATE, NOTE = RATE * 180 / 1000,
           GAP = RATE * 75 / 1000, FRAMES = 2 * NOTE + GAP,
           EDGE = RATE * 8 / 1000, CHUNK = 96 };
    esp_codec_dev_sample_info_t format = { .sample_rate = RATE, .bits_per_sample = 16, .channel = 2 };
    int saved = 0;
    bool muted = false, changed = false, wrote = false;
    bool ok = esp_codec_dev_open(speaker, &format) == ESP_CODEC_DEV_OK &&
              esp_codec_dev_get_out_vol(speaker, &saved) == ESP_CODEC_DEV_OK &&
              esp_codec_dev_get_out_mute(speaker, &muted) == ESP_CODEC_DEV_OK;
    if (ok && muted) atomic_store(&audio, "es8311-muted");
    if (ok && !muted && still_visible(expected)) {
        changed = true; /* Restore even on partial driver failure. */
        ok = esp_codec_dev_set_out_vol(speaker, 55) == ESP_CODEC_DEV_OK;
        /* Worker-private 384-byte buffer; not on the UI or worker stack. */
        static int16_t pcm[2 * CHUNK];
        for (int base = 0; ok && base < FRAMES && still_visible(expected); base += CHUNK) {
            int n = FRAMES - base < CHUNK ? FRAMES - base : CHUNK;
            for (int j = 0; j < n; ++j) {
                const int i = base + j;
                const int t = i < NOTE ? i : i - NOTE - GAP;
                int sample = 0;
                if (t >= 0) {
                    const int period = i < NOTE ? RATE / 750 : RATE / 1000;
                    const int phase = t % period;
                    int ramp = t < EDGE ? t : EDGE;
                    if (NOTE - 1 - t < ramp) ramp = NOTE - 1 - t;
                    const int tri = (phase < period / 2 ? phase : period - phase) - period / 4;
                    sample = tri * 8192 / (period / 4) * ramp / EDGE;
                }
                pcm[2 * j] = pcm[2 * j + 1] = (int16_t)sample;
            }
            ok = esp_codec_dev_write(speaker, pcm, n * 2 * sizeof(*pcm)) == ESP_CODEC_DEV_OK;
            wrote |= ok;
        }
    }
    /* The final write enqueues DMA. Don't raise gain or shut the PA down
     * under the tail (BSP default ring: 6 x 240 frames at 48 kHz = 30 ms). */
    if (wrote) vTaskDelay(pdMS_TO_TICKS(35) + 1);
    if (changed && esp_codec_dev_set_out_vol(speaker, saved) != ESP_CODEC_DEV_OK) ok = false;
    if (esp_codec_dev_close(speaker) != ESP_CODEC_DEV_OK) ok = false;
    if (ok && wrote) atomic_store(&audio, "es8311");
    return ok;
}

/* Off between pulses, and never start a pulse for a retired question. */
static bool buzz(uint32_t expected)
{
    unsigned pulses = 0;
    for (unsigned i = 0; i < 2 && still_visible(expected); ++i) {
        esp_err_t start = bsp_motor_set_strength(75);
        if (start == ESP_OK) {
            for (unsigned j = 0; j < 6 && still_visible(expected); ++j)
                vTaskDelay(pdMS_TO_TICKS(20));
        }
        esp_err_t stop = bsp_motor_set(false);
        if (start != ESP_OK || stop != ESP_OK) return false;
        ++pulses;
        if (i == 0 && still_visible(expected)) vTaskDelay(pdMS_TO_TICKS(90));
    }
    ESP_LOGI(TAG, "haptic generation=%lu pulses=%u motor=off", (unsigned long)expected, pulses);
    return true;
}

static void alert_task(void *unused)
{
    (void)unused;
    /* v1.1/1.2 repurposes the old LED pad for I2C SCL. Use only a
     * positively identified right Interaction module on those revisions. */
    bsp_board_variant_t variant;
    bool known = bsp_board_variant_get(&variant) == ESP_OK;
    bool has_led = known && variant == BSP_BOARD_VARIANT_V1_0 && bsp_led_set(false) == ESP_OK;
    if (has_led) atomic_store(&light, "bsp-status-led");
    bool discover = known && !has_led && right_led_start();
    bool motor = known && bsp_motor_init() == ESP_OK && bsp_motor_set(false) == ESP_OK;
    esp_codec_dev_handle_t speaker = !motor && known ? init_speaker() : NULL;
    atomic_store(&audio, motor ? "off-haptic" : speaker ? "untested" : "unavailable");
    uint32_t handled = 0;
    bool lit = false;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, discover ? pdMS_TO_TICKS(500) : portMAX_DELAY);
        portENTER_CRITICAL(&lock);
        uint32_t current = generation;
        bool pending = visible[0] != '\0';
        bool illuminate = pending || completion_visible;
        portEXIT_CRITICAL(&lock);
        if (discover) {
            const char *backend = right_led_sync(illuminate);
            atomic_store(&light, backend);
            atomic_store(&light_on, illuminate && strcmp(backend, "screen") != 0);
        }
        if (has_led && lit != illuminate) {
            if (bsp_led_set(illuminate) == ESP_OK) lit = illuminate;
            else {
                (void)bsp_led_set(false);
                has_led = false;
                atomic_store(&light, "screen");
                lit = false;
                ESP_LOGW(TAG, "Status LED write failed; light=screen");
            }
        }
        if (!discover) atomic_store(&light_on, lit);
        if (current == handled) continue;
        handled = current;
        if (pending && motor && !buzz(current)) {
            (void)bsp_motor_set(false);
            motor = false;
            speaker = init_speaker();
            atomic_store(&audio, speaker ? "untested" : "unavailable");
            ESP_LOGW(TAG, "Motor unavailable; reverting to light and sound");
        }
        if (pending && speaker && !chime(speaker, current)) {
            speaker = NULL; /* Don't retry broken hardware on redraw or poll. */
            atomic_store(&audio, "unavailable");
            ESP_LOGW(TAG, "Speaker unavailable; visual alert retained");
        }
    }
}

void reply_alert_start(void)
{
    TaskHandle_t task;
    if (xTaskCreate(alert_task, "reply_alert", 4096, NULL, 3, &task) != pdPASS) {
        atomic_store(&audio, "unavailable");
        ESP_LOGW(TAG, "Alert worker unavailable; light=screen");
        return;
    }
    portENTER_CRITICAL(&lock);
    worker = task;
    portEXIT_CRITICAL(&lock);
    xTaskNotifyGive(task); /* Reconcile updates that preceded task creation. */
}
