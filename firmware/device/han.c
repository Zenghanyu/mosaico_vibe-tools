/* Binary-search the sparse set of GB2312 level-one and punctuation glyphs.
 * Each fixed record is big-endian BMP codepoint + 32 bytes (16x16 pixels). */
#include "lvgl.h"
#include <stdint.h>

extern const uint8_t han_bits[] asm("_binary_han_bin_start");
extern const uint8_t han_end[] asm("_binary_han_bin_end");
enum { RECORD = 34 };
static bool glyph(const lv_font_t *font, lv_font_glyph_dsc_t *g, uint32_t cp, uint32_t next)
{
    (void)font;
    (void)next;
    size_t lo = 0, hi = ((uintptr_t)han_end - (uintptr_t)han_bits) / RECORD;
    while (lo < hi) {
        size_t mid = lo + (hi - lo)/2;
        const uint8_t *p = han_bits + RECORD*mid;
        uint32_t code = (uint32_t)p[0] * 256 + p[1];
        if (cp < code) hi = mid;
        else if (cp > code) lo = mid + 1;
        else {
            *g = (lv_font_glyph_dsc_t){.adv_w=16, .box_w=16, .box_h=16, .ofs_y=-2,
                .stride=2, .format=LV_FONT_GLYPH_FORMAT_A1, .gid.index=mid};
            return true;
        }
    }
    return false;
}
static const void *bitmap(lv_font_glyph_dsc_t *g, lv_draw_buf_t *out)
{
    const uint8_t *src = han_bits + (size_t)g->gid.index * RECORD + 2;
    if (g->req_raw_bitmap) return src;
    if (!out) return NULL;
    for (unsigned y=0; y < 16; ++y) {
        uint8_t *row = out->data + y * out->header.stride;
        for (unsigned x=0; x < 16; ++x) row[x] = src[2*y + x/8] & (0x80 >> (x%8)) ? 255 : 0;
    }
    return out;
}
const lv_font_t reply_han_font = {
    .get_glyph_dsc=glyph, .get_glyph_bitmap=bitmap, .line_height=20, .base_line=5,
    .static_bitmap=1, .fallback=&lv_font_source_han_sans_sc_16_cjk,
};
