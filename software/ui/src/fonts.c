#include "fonts.h"

#include <stdint.h>
#include <string.h>

lv_font_t ui_font_14, ui_font_20, ui_font_28, ui_font_40;

/* ドットの字：unscii_8 を、横 sx2 / 2 倍・縦 sy 倍にする（横は 0.5 刻み。1.5 倍なら、元の列を 2、1、2、1 px の
 * 幅に広げる）。行の高さとベースラインは、同じ大きさの Montserrat に合わせる。
 * 倍率は user_data に入れる（ui_font_N には中身が写されるので、外側の構造体には頼れない） */
static lv_font_t pixel_14, pixel_20, pixel_28, pixel_40;
static bool pixel_now;

static int sx2_of(const lv_font_t *font)
{
    return (int)((uintptr_t)font->user_data >> 8);
}

static int sy_of(const lv_font_t *font)
{
    return (int)((uintptr_t)font->user_data & 0xFF);
}

static int scale_x(int v, int sx2)
{
    return (v * sx2 + 1) / 2;
}

static bool pixel_glyph_dsc(const lv_font_t *font, lv_font_glyph_dsc_t *dsc, uint32_t letter, uint32_t letter_next)
{
    const lv_font_t *base = &lv_font_unscii_8;
    if (!base->get_glyph_dsc(base, dsc, letter, letter_next))
        return false;
    const int sx2 = sx2_of(font), sy = sy_of(font);
    dsc->adv_w = (uint16_t)scale_x(dsc->adv_w, sx2);
    dsc->box_w = (uint16_t)scale_x(dsc->box_w, sx2);
    dsc->box_h = (uint16_t)(dsc->box_h * sy);
    dsc->ofs_x = (int16_t)scale_x(dsc->ofs_x, sx2);
    dsc->ofs_y = (int16_t)(dsc->ofs_y * sy);
    dsc->format = LV_FONT_GLYPH_FORMAT_A8;  /* 描く側には、拡大した 8 ビットの絵を渡す */
    return true;
}

/* unscii_8 の 1 ビットの絵（行の間に詰め物なし、上の桁から）を読み、拡大して draw_buf に描く */
static const void *pixel_glyph_bitmap(lv_font_glyph_dsc_t *g, lv_draw_buf_t *draw_buf)
{
    const int sx2 = sx2_of(g->resolved_font), sy = sy_of(g->resolved_font);
    if (!draw_buf || g->box_w == 0 || g->box_h == 0)
        return NULL;

    /* 元の字の大きさ */
    const lv_font_fmt_txt_dsc_t *fdsc = lv_font_unscii_8.dsc;
    const lv_font_fmt_txt_glyph_dsc_t *src = &fdsc->glyph_dsc[g->gid.index];
    lv_font_glyph_dsc_t raw = *g;
    raw.resolved_font = &lv_font_unscii_8;
    raw.box_w = src->box_w;
    raw.box_h = src->box_h;
    raw.stride = 0;
    raw.req_raw_bitmap = 1;
    const uint8_t *bits = lv_font_unscii_8.get_glyph_bitmap(&raw, NULL);
    if (!bits)
        return NULL;

    const uint32_t stride = draw_buf->header.stride;
    const int out_w = g->box_w;
    uint8_t *out = draw_buf->data;
    for (int y = 0; y < raw.box_h; y++) {
        uint8_t *row = out + (size_t)y * sy * stride;
        const uint32_t first = (uint32_t)y * raw.box_w;
        for (int ox = 0; ox < out_w; ox++) {
            uint32_t bit = first + (uint32_t)(ox * 2 / sx2);
            row[ox] = (bits[bit >> 3] >> (7 - (bit & 7))) & 1 ? 0xFF : 0x00;
        }
        for (int r = 1; r < sy; r++)
            memcpy(row + (size_t)r * stride, row, (size_t)out_w);
    }
    return draw_buf;
}

static void make_pixel(lv_font_t *f, const lv_font_t *montserrat, int sx2, int sy)
{
    memset(f, 0, sizeof *f);
    f->user_data = (void *)(uintptr_t)((sx2 << 8) | sy);
    f->get_glyph_dsc = pixel_glyph_dsc;
    f->get_glyph_bitmap = pixel_glyph_bitmap;
    f->line_height = montserrat->line_height;
    f->base_line = montserrat->base_line;
    f->underline_position = montserrat->underline_position;
    f->underline_thickness = montserrat->underline_thickness;
    f->kerning = LV_FONT_KERNING_NONE;
    f->static_bitmap = 0;      /* 絵は、そのつど拡大して作る */
    f->fallback = montserrat;  /* アイコンなど、unscii にない字 */
}

static void load(bool pixel)
{
    ui_font_14 = pixel ? pixel_14 : lv_font_montserrat_14;
    ui_font_20 = pixel ? pixel_20 : lv_font_montserrat_20;
    ui_font_28 = pixel ? pixel_28 : lv_font_montserrat_28;
    ui_font_40 = pixel ? pixel_40 : lv_font_montserrat_40;
}

void fonts_init(void)
{
    /* 字の大きさ（幅 × 高さ）：14 は 8 × 16（昔の端末の字）、20 は 12 × 16、28 は 16 × 24、40 は 24 × 32 */
    make_pixel(&pixel_14, &lv_font_montserrat_14, 2, 2);
    make_pixel(&pixel_20, &lv_font_montserrat_20, 3, 2);
    make_pixel(&pixel_28, &lv_font_montserrat_28, 4, 3);
    make_pixel(&pixel_40, &lv_font_montserrat_40, 6, 4);
    load(false);
}

void fonts_set_pixel(bool pixel)
{
    if (pixel == pixel_now)
        return;
    pixel_now = pixel;
    load(pixel);
    lv_obj_report_style_change(NULL);   /* 字の幅と高さが変わるので、すべての部品を測り直す */
}
