/* Reuse both original 16px assets. LVGL supplies one A8 draw buffer per
 * glyph; expand into it, never retain a framebuffer-sized glyph cache. */
#include "lvgl.h"
#include <stdint.h>
#include <string.h>

extern const uint8_t han_bits[] asm("_binary_han_bin_start");
extern const uint8_t han_end[] asm("_binary_han_bin_end");
enum { RECORD = 34 };
#define SOURCE_HAN (UINT32_C(1) << 31)
static const lv_font_t *const source = &lv_font_source_han_sans_sc_16_cjk;
static bool glyph(const lv_font_t *font, lv_font_glyph_dsc_t *g, uint32_t cp, uint32_t next)
{
    (void)font;
    size_t lo = 0, hi = ((uintptr_t)han_end - (uintptr_t)han_bits) / RECORD;
    while (lo < hi) {
        size_t mid = lo + (hi - lo)/2;
        const uint8_t *p = han_bits + RECORD*mid;
        uint32_t code = (uint32_t)p[0] * 256 + p[1];
        if (cp < code) hi = mid;
        else if (cp > code) lo = mid + 1;
        else {
            *g = (lv_font_glyph_dsc_t){.adv_w=32, .box_w=32, .box_h=32, .ofs_y=-4,
                .format=LV_FONT_GLYPH_FORMAT_A8, .gid.index=mid};
            return true;
        }
    }
    if (!source->get_glyph_dsc(source, g, cp, next) || g->is_placeholder) return false;
    g->adv_w *= 2; g->box_w *= 2; g->box_h *= 2;
    g->ofs_x *= 2; g->ofs_y *= 2;
    g->gid.index |= SOURCE_HAN;
    g->format = LV_FONT_GLYPH_FORMAT_A8;
    return true;
}
static const void *bitmap(lv_font_glyph_dsc_t *g, lv_draw_buf_t *out)
{
    if (!out || g->req_raw_bitmap) return NULL;
    const uint8_t *src;
    bool packed4 = (g->gid.index & SOURCE_HAN) != 0;
    if (packed4) {
        /* Pinned Source Han: plain 4bpp, contiguous nibbles (odd widths
         * share a byte across rows). Use the backend's glyph index. */
        lv_font_glyph_dsc_t original = {.resolved_font=source, .req_raw_bitmap=1};
        original.gid.index = g->gid.index & ~SOURCE_HAN;
        src = source->get_glyph_bitmap(&original, NULL);
    } else src = han_bits + (size_t)g->gid.index * RECORD + 2;
    unsigned w = g->box_w/2, h = g->box_h/2, stride = out->header.stride;
    for (unsigned y=0; y < h; ++y) {
        uint8_t *row = out->data + 2*y*stride;
        for (unsigned x=0; x < w; ++x) {
            unsigned i = y*w+x;
            uint8_t a = packed4 ? ((src[i/2] >> ((i&1) ? 0 : 4)) & 15)*17 :
                                  ((src[i/8] & (0x80 >> (i&7))) ? 255 : 0);
            row[2*x] = row[2*x+1] = a;
        }
        memcpy(row + stride, row, g->box_w);
    }
    lv_draw_buf_flush_cache(out, NULL);
    return out;
}
const lv_font_t reply_han_font = {
    .get_glyph_dsc=glyph, .get_glyph_bitmap=bitmap, .line_height=40, .base_line=10,
};
