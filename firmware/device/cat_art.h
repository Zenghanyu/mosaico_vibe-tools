#pragma once
#include <string.h>

#include "miniz.h" /* ESP ROM: no inflate code in the OTA image */
#include "esp_heap_caps.h"
#include "lvgl.h"

enum { CAT_IDLE, CAT_WORK, CAT_TAP, CAT_ASK, CAT_ART_COUNT };

/* Include in ui.c only. Call under the display lock. The first call expands
 * the four images into one permanent PSRAM block; subsequent calls only look
 * up the descriptor. If PSRAM is unavailable, omit the art, not the controls. */
static inline const lv_image_dsc_t *cat_art(int pose)
{
    enum { side = 144, stride = side / 2, bytes = 16 * 4 + side * stride };
    static const uint8_t packed[] = {
#include "cat_art_data.inc"
    };
    static lv_image_dsc_t images[CAT_ART_COUNT];
    if ((unsigned)pose >= CAT_ART_COUNT) return NULL;
    if (!images[0].data) {
        uint8_t *base = heap_caps_aligned_alloc(64, bytes * CAT_ART_COUNT,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!base) return NULL;
        /* The high-level ROM helper puts its large Huffman tables on the
         * stack. Keep the low-level inflater state in temporary PSRAM. */
        tinfl_decompressor *dec = heap_caps_malloc(sizeof(*dec), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!dec) {
            heap_caps_free(base);
            return NULL;
        }
        size_t in = sizeof(packed), out = bytes * CAT_ART_COUNT;
        tinfl_init(dec);
        tinfl_status status = tinfl_decompress(dec, packed, &in, base, base, &out,
                                               TINFL_FLAG_PARSE_ZLIB_HEADER |
                                               TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        heap_caps_free(dec);
        if (status != TINFL_STATUS_DONE || out != bytes * CAT_ART_COUNT) {
            heap_caps_free(base);
            return NULL;
        }
        for (unsigned i = 0; i < CAT_ART_COUNT; ++i) {
            images[i] = (lv_image_dsc_t){
                .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I4,
                            .w = side, .h = side, .stride = stride },
                .data_size = bytes, .data = base + i * bytes,
            };
        }
    }
    return &images[pose];
}

/* Render each layout size once. Some indexed-image backends repeat source
 * rows when transforming the I4 image; give LVGL a 1:1 bitmap instead. */
static inline const lv_image_dsc_t *cat_bitmap(int pose, unsigned side)
{
    const lv_image_dsc_t *src = cat_art(pose);
    if (!src || side == src->header.w) return src;
    /* Idle, work, tap, small ask, large ask. Layout sizes are fixed. */
    static lv_image_dsc_t variants[5];
    unsigned slot = pose == CAT_ASK && side > 60 ? 4 : (unsigned)pose;
    lv_image_dsc_t *dst = &variants[slot];
    if (dst->data) return dst->header.w == side ? dst : NULL;
    unsigned stride = lv_draw_buf_width_to_stride(side, LV_COLOR_FORMAT_I4);
    size_t bytes = 64 + stride * side;
    uint8_t *data = heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!data) return NULL;
    memcpy(data, src->data, 64);
    memset(data + 64, 0, bytes - 64);
    for (unsigned y=0; y<side; ++y) {
        const uint8_t *in = src->data + 64 + (y*src->header.h/side)*src->header.stride;
        uint8_t *out = data + 64 + y*stride;
        for (unsigned x=0; x<side; ++x) {
            unsigned sx = x*src->header.w/side;
            unsigned nibble = (in[sx/2] >> ((sx & 1) ? 0 : 4)) & 15;
            out[x/2] |= nibble << ((x & 1) ? 0 : 4);
        }
    }
    *dst = (lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_I4,
        .w=side, .h=side, .stride=stride}, .data_size=bytes, .data=data};
    return dst;
}
