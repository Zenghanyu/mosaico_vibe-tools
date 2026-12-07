/* Camera DMA belongs to esp_video. Never pass its pointer to TinyUSB or Iris.
 * Worker owns borrowed frames and the driver; USB task owns EP0 staging. One
 * authenticated ciphertext snapshot, no frame queue. See capture protocol. */
#include "private_camera.h"
#include "bsp/esp_mosaico.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mosaico_module_camera.h"
#include "psa/crypto.h"
#include "tusb.h"
#include <stdio.h>
#include <string.h>

enum { SIDE=224, PIXELS=SIDE*SIDE, NONCE=12, TAG=16, PAGE=1024, TOTAL=NONCE+PIXELS+TAG,
       JOIN=0x70, STATUS, PAGE_READ, NEXT, STOP, RENEW, LEASE_MS=1200, IFACE=4 };
/* All fields except worker-owned buffers are guarded by mux. No lock across
 * SDK calls, DMA, crypto or USB I/O. Pending TinyUSB transactions carry only
 * ciphertext. The reader generates a new private key for each process. */
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static struct {
    TaskHandle_t worker;
    uint32_t generation;
    int64_t deadline;
    char id[37];
    uint8_t token[16], key[16];
    bool bound, wanted, ready, delivered, stopping, using_driver;
    uint8_t *cipher;
} s;
static uint8_t command[68], staging[PAGE]; /* USB task only. */
static int64_t now_ms(void) { return esp_timer_get_time()/1000; }
static void wipe(void *p, size_t n) { volatile uint8_t *v=p; while (n--) *v++=0; }
static void reset_locked(void)
{
    ++s.generation; s.id[0]=0; s.bound=s.wanted=s.ready=s.delivered=false;
    s.deadline=0; wipe(s.key,16); wipe(s.token,16);
}
static void wake(void) { if (s.worker) xTaskNotifyGive(s.worker); }
void pc_revoke(void)
{
    taskENTER_CRITICAL(&mux); reset_locked(); taskEXIT_CRITICAL(&mux);
    wake();
}
bool pc_consent(const char *id)
{
    if (!reply_uuid(id)) return false;
    taskENTER_CRITICAL(&mux);
    bool ok = s.worker && !s.id[0] && !s.stopping;
    if (ok) { ++s.generation; memcpy(s.id,id,37); s.deadline=now_ms()+10000; }
    taskEXIT_CRITICAL(&mux); return ok;
}
bool pc_armed(const char *id)
{
    taskENTER_CRITICAL(&mux);
    bool ok = *id && strcmp(s.id,id)==0 && now_ms()<s.deadline;
    taskEXIT_CRITICAL(&mux); return ok;
}
static bool current(uint32_t g)
{
    taskENTER_CRITICAL(&mux);
    bool ok = s.bound && s.generation==g && now_ms()<s.deadline;
    taskEXIT_CRITICAL(&mux); return ok;
}
/* OUT: UUID ASCII, process token, private AES key. Renew only a matching
 * owner. STOP can't tear down another reader. No host command can arm. */
static void process(uint8_t op)
{
    taskENTER_CRITICAL(&mux);
    if (s.id[0] && now_ms()>=s.deadline) reset_locked();
    bool id = s.id[0] && !memcmp(command,s.id,36);
    bool match = id && s.bound && !memcmp(command+36,s.token,16) && !memcmp(command+52,s.key,16);
    if (op==JOIN && id && !s.bound) {
        memcpy(s.token,command+36,16); memcpy(s.key,command+52,16);
        s.bound=s.wanted=match=true;
    }
    if (match) {
        s.deadline=now_ms()+LEASE_MS;
        if (op==STOP) reset_locked();
        if (op==NEXT && s.ready) { s.ready=false; s.wanted=true; }
    }
    taskEXIT_CRITICAL(&mux); wipe(command,sizeof(command)); wake();
}
bool tud_vendor_control_xfer_cb(uint8_t port, uint8_t stage, const tusb_control_request_t *r)
{
    if (r->wIndex!=IFACE) return false;
    unsigned op=r->bRequest;
    if (r->bmRequestType==0x41 && (op==JOIN || op==NEXT || op==STOP || op==RENEW) && !r->wValue && r->wLength==sizeof(command)) {
        if (stage==CONTROL_STAGE_SETUP) { wipe(command,sizeof command); return tud_control_xfer(port,r,command,sizeof(command)); }
        if (stage==CONTROL_STAGE_DATA) process(op);
        return true;
    }
    if (r->bmRequestType!=0xc1) return false;
    size_t off=(size_t)r->wValue*PAGE;
    size_t n=off<TOTAL ? TOTAL-off : 0;
    if (n>PAGE) n=PAGE;
    bool stat=op==STATUS && r->wLength==1 && r->wValue==0;
    if (!stat && !(op==PAGE_READ && n && r->wLength==n)) return false;
    if (stage!=CONTROL_STAGE_SETUP) return true;
    taskENTER_CRITICAL(&mux);
    bool live=s.bound && now_ms()<s.deadline;
    if (stat) { staging[0]=live ? (s.ready ? 2 : 1) : 0; n=1; }
    else if (live && s.ready) {
        memcpy(staging,s.cipher+off,n);
        if (off+n==TOTAL) s.delivered=true;
    } else n=0;
    taskEXIT_CRITICAL(&mux);
    return n && tud_control_xfer(port,r,staging,n);
}
/* Center-square crop then downsample and rotate CCW to model-upright as in
 * BSP's AI profile. UYVY byte 2*x+1 is luminance, independent of chroma. */
static bool sample(const mosaico_camera_frame_t *f, uint8_t *raw)
{
    if (f->pixel_format!=V4L2_PIX_FMT_UYVY || !f->data || f->width<SIDE || f->height<SIDE ||
        f->width>2048 || f->height>1536) return false;
    size_t stride=f->bytes_per_line ? f->bytes_per_line : 2*f->width;
    if (stride<2*f->width || stride>f->size/f->height) return false;
    unsigned side=f->width<f->height ? f->width : f->height;
    for (unsigned y=0; y<SIDE; ++y) {
        unsigned sx=(f->width-side)/2 + (SIDE-1-y)*side/SIDE;
        for (unsigned x=0; x<SIDE; ++x) {
            unsigned sy=(f->height-side)/2+x*side/SIDE;
            raw[y*SIDE+x]=((const uint8_t *)f->data)[sy*stride+sx*2+1];
        }
    }
    return true;
}
static bool seal(const uint8_t key[16], const uint8_t *raw, uint8_t *out)
{
    psa_key_attributes_t a=PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a,PSA_KEY_TYPE_AES); psa_set_key_bits(&a,128);
    psa_set_key_algorithm(&a,PSA_ALG_GCM); psa_set_key_usage_flags(&a,PSA_KEY_USAGE_ENCRYPT);
    psa_key_id_t k; size_t n=0;
    if (psa_import_key(&a,key,16,&k)!=PSA_SUCCESS) return false;
    bool ok=psa_generate_random(out,NONCE)==PSA_SUCCESS &&
        psa_aead_encrypt(k,PSA_ALG_GCM,out,NONCE,NULL,0,raw,PIXELS,out+NONCE,PIXELS+TAG,&n)==PSA_SUCCESS && n==PIXELS+TAG;
    return psa_destroy_key(k)==PSA_SUCCESS && ok;
}
static void worker(void *unused)
{
    (void)unused;
    mosaico_camera_handle_t cam=NULL;
    uint32_t owner=0;
    mosaico_camera_frame_t f;
    bool borrowed=false;
    uint8_t *raw=NULL;
    for (;;) {
        taskENTER_CRITICAL(&mux);
        if (s.id[0] && now_ms()>=s.deadline) reset_locked();
        uint32_t g=s.generation;
        bool live=s.bound, take=live && s.wanted;
        uint8_t key[16];
        if (take) { s.wanted=false; memcpy(key,s.key,16); }
        if (take) s.using_driver=true;
        taskEXIT_CRITICAL(&mux);
        if (!live || owner!=g) {
            /* del stops, closes, unregisters and releases the slot. Don't
             * discard the handle or re-arm if driver cleanup fails. */
            if (borrowed) {
                if (mosaico_camera_return_frame(cam,&f)!=ESP_OK) { pc_revoke(); wipe(key,16); vTaskDelay(pdMS_TO_TICKS(20)); continue; }
                borrowed=false;
            }
            if (cam && mosaico_camera_del(cam)!=ESP_OK) { pc_revoke(); wipe(key,16); vTaskDelay(pdMS_TO_TICKS(20)); continue; }
            cam=NULL; owner=g;
            taskENTER_CRITICAL(&mux); s.using_driver=take; taskEXIT_CRITICAL(&mux);
            if (raw) { wipe(raw,PIXELS); free(raw); raw=NULL; }
        }
        if (!take) { ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(20)); continue; }
        bool ok=current(g);
        if (ok && !raw) raw=heap_caps_malloc(PIXELS,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        ok=ok && raw;
        if (ok && !cam) {
            mosaico_camera_config_t cfg=MOSAICO_CAMERA_DEFAULT_CONFIG();
            cfg.slot=MOSAICO_MODULE_MGR_SLOT_LEFT; cfg.frame_timeout_ms=500; cfg.discovery_timeout_ms=2000;
            ok=mosaico_camera_new(&cfg,&cam)==ESP_OK && current(g) && mosaico_camera_open(cam)==ESP_OK &&
               current(g) && mosaico_camera_start_stream(cam)==ESP_OK;
        }
        ok=ok && current(g) && mosaico_camera_get_frame(cam,&f)==ESP_OK;
        if (ok) {
            ok=current(g) && sample(&f,raw);
            borrowed=mosaico_camera_return_frame(cam,&f)!=ESP_OK;
            if (borrowed) ok=false;
        }
        if (ok && current(g)) ok=seal(key,raw,s.cipher);
        wipe(key,16);
        if (raw) wipe(raw,PIXELS);
        taskENTER_CRITICAL(&mux);
        if (g==s.generation) {
            if (ok && now_ms()<s.deadline) s.ready=true;
            else reset_locked();
        }
        taskEXIT_CRITICAL(&mux);
    }
}
static int nibble(char c) { return c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : -1; }
enum { RPC_GESTURE_ANSWER = 8, RPC_GESTURE_SCROLL = 9 };
static esp_err_t gesture_action(const esp_iris_rpc_request_t *r,uint8_t *out,size_t cap,size_t *used,void *ctx)
{
    /* Canonical JSON.stringify({id,index,session}); reject trailing bytes,
     * duplicate keys, negative/fractional/out-of-range values, embedded NUL. */
    static const char form[]="{\"id\":\"00000000-0000-0000-0000-000000000000\",\"index\":0,\"session\":\"00000000000000000000000000000000\"}";
    char id[37]={0}, canonical[sizeof(form)], hex[33]={0}; uint8_t token[16];
    bool scroll = r->method_id == RPC_GESTURE_SCROLL;
    unsigned idx=0; int status=400, scroll_y=-1;
    if (r->payload_size==sizeof(form)-1) {
        memcpy(id,r->payload+7,36); idx=r->payload[53]-'0'; memcpy(hex,r->payload+66,32);
        bool valid=reply_uuid(id) && idx<(scroll ? 2 : REPLY_MAX_OPTIONS);
        for (unsigned i=0;i<16;i++) { int a=nibble(hex[2*i]),b=nibble(hex[2*i+1]); if (a<0 || b<0) {valid=false; break;} token[i]=(a<<4)|b; }
        int n=snprintf(canonical,sizeof canonical,"{\"id\":\"%s\",\"index\":%u,\"session\":\"%s\"}",id,idx,hex);
        if (valid && n==(int)r->payload_size && !memcmp(canonical,r->payload,n)) {
            status=409; reply_device_t *d=ctx;
            if (bsp_display_lock(250)) {
                uint64_t now=reply_now_ms(), version=d->state.version; reply_expire(&d->state,now);
                if (version!=d->state.version) pc_revoke();
                taskENTER_CRITICAL(&mux);
                bool authorized = s.delivered && s.bound && now_ms()<s.deadline &&
                    !strcmp(s.id,id) && !memcmp(s.token,token,16) && !strcmp(d->shown_id,id) &&
                    !strcmp(d->state.prompt.id,id) && d->state.version==d->shown_version && d->state.index<0;
                if (!scroll && authorized && reply_choose(&d->state,id,d->shown_version,idx,now)) {
                    reset_locked(); status=200;
                }
                taskEXIT_CRITICAL(&mux);
                if (scroll && authorized && (scroll_y=device_scroll_question(idx==1))>=0) status=200;
                bsp_display_unlock();
                if (!scroll && status==200) wake();
            } else status=503;
        }
    }
    int n = scroll && status==200
        ? snprintf((char *)out,cap,"{\"status\":200,\"index\":null,\"scroll_y\":%d}",scroll_y)
        : snprintf((char *)out,cap,"{\"status\":%d,\"index\":null}",status);
    if (n<0 || (size_t)n>=cap) return ESP_ERR_INVALID_SIZE;
    *used=n; return ESP_OK;
}
/* A planned restart must not leave DVP DMA addressing the next app. Do not
 * proceed on a stuck driver; stop transfers and let physical reset recover. */
static void quiesce(void)
{
    taskENTER_CRITICAL(&mux); s.stopping=true; reset_locked(); taskEXIT_CRITICAL(&mux);
    wake();
    for (;;) {
        taskENTER_CRITICAL(&mux); bool busy=s.using_driver; taskEXIT_CRITICAL(&mux);
        if (!busy) return;
        vTaskDelay(1);
    }
}
esp_err_t pc_start(reply_device_t *d)
{
    if (psa_crypto_init()!=PSA_SUCCESS) return ESP_FAIL;
    s.cipher=heap_caps_calloc(1,TOTAL,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!s.cipher) return ESP_ERR_NO_MEM;
    if (esp_register_shutdown_handler(quiesce)!=ESP_OK) return ESP_FAIL;
    for (uint16_t method=RPC_GESTURE_ANSWER; method<=RPC_GESTURE_SCROLL; ++method) {
        esp_err_t err=esp_iris_rpc_register(0x4f4d,method,gesture_action,d);
        if (err!=ESP_OK) return err;
    }
    return xTaskCreate(worker,"pc_capture",8192,NULL,4,&s.worker)==pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
