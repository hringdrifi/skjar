/*
 * skjar-term の画面。
 *
 * 描き方：画面いっぱいの部品を 1 つ置き、描く時（LV_EVENT_DRAW_MAIN）にセルを読んで描く。ラベルを行ごとに
 * 作るより軽く、色や飾りもセルごとに変えられる。同じ色の続いた半角の字は 1 回で描き（字の幅がセルと同じ
 * 等幅のフォントのとき）、全角の字は 2 セルの真ん中に 1 字ずつ描く。罫線（U+2500〜）とブロック（U+2580〜）は
 * フォントの字を使わず、セルの大きさの線と四角で描く（日本語のフォントでは罫線が全角の幅で、はみ出すため）。
 * 書き換わった行と、カーソルのあった所だけを描き直す。
 *
 * キー：keys_source.c の編集用（Ctrl、Shift、Home など）で読み、vt_encode_key でシェルに送る。
 *   Shift + PageUp / PageDown：遡って見る（指で上下になぞっても同じ）。何か打てば、いちばん下に戻る
 *   Ctrl + Shift + Q：シェルを終わらせて、アプリを終える（シェルで exit しても終わる）
 */
#include "term_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "keys_source.h"
#include "lvgl_private.h"   /* lv_layer_t の描く範囲（_clip_area） */
#include "pty.h"
#include "skin.h"
#include "fonts.h"
#include "vt.h"

#define SCREEN_W 1920
#define SCREEN_H 480
#define FONT_MAX_BYTES (32u * 1024 * 1024)
#define READ_MAX (256 * 1024)       /* 1 回の poll で読むシェルの出力の上限（描く暇を残す） */

static term_options_t opt;
static vt_t *vt;
static lv_obj_t *grid;
static lv_obj_t *badge;             /* 右上の札：遡っているとき、シェルが終わったとき */
static const lv_font_t *font;
static bool mono;                   /* 半角の字の幅が、どれもセルの幅と同じ */
static int cell_w, cell_h, cols, rows, grid_x, grid_y;
static int view_off;                /* 遡っている行の数（0 ならいちばん下） */
static unsigned long last_scrolled;
static int last_cx = -1, last_cy = -1;
static bool last_cvis;
static bool started, ended;
static int drag_start_y, drag_start_off;
static bool dragging;

static uint32_t color_fg, color_bg, color_cursor;

/* ---- 色 ---- */

static const uint32_t base16[16] = {
    0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
    0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff,
};

static uint32_t index_rgb(int i)
{
    if (i < 16)
        return base16[i];
    if (i < 232) {
        static const uint8_t level[6] = { 0, 95, 135, 175, 215, 255 };
        i -= 16;
        return ((uint32_t)level[i / 36] << 16) | ((uint32_t)level[(i / 6) % 6] << 8) | level[i % 6];
    }
    uint32_t g = (uint32_t)(8 + (i - 232) * 10);
    return (g << 16) | (g << 8) | g;
}

static uint32_t mix(uint32_t a, uint32_t b)
{
    return (((a >> 16 & 255) + (b >> 16 & 255)) / 2) << 16 | (((a >> 8 & 255) + (b >> 8 & 255)) / 2) << 8
         | (((a & 255) + (b & 255)) / 2);
}

/* セルの字と地の色（太字は明るい色、反転、薄く、隠す） */
static void cell_colors(const vt_cell_t *c, uint32_t *fg, uint32_t *bg)
{
    uint32_t a = VT_ATTRS(c->ch);
    uint32_t f = c->fg, b = c->bg;
    if ((a & VT_ATTR_BOLD) && VT_COLOR_KIND(f) == 1 && (f & 255) < 8)
        f = VT_COLOR_INDEX((f & 255) + 8);
    uint32_t fr = VT_COLOR_KIND(f) == 0 ? color_fg : VT_COLOR_KIND(f) == 1 ? index_rgb(f & 255) : (f & 0xFFFFFF);
    uint32_t br = VT_COLOR_KIND(b) == 0 ? color_bg : VT_COLOR_KIND(b) == 1 ? index_rgb(b & 255) : (b & 0xFFFFFF);
    if (a & VT_ATTR_INVERSE) {
        uint32_t t = fr;
        fr = br;
        br = t;
    }
    if (a & VT_ATTR_DIM)
        fr = mix(fr, br);
    if (a & VT_ATTR_HIDDEN)
        fr = br;
    *fg = fr;
    *bg = br;
}

/* ---- フォント ---- */

static const char *const font_candidates[] = {
#if defined(_WIN32)
    "C:\\Windows\\Fonts\\BIZ-UDGothicR.ttc",                    /* BIZ UDゴシック（等幅。\\ がバックスラッシュ） */
    "C:\\Windows\\Fonts\\msgothic.ttc",                         /* MS ゴシック（等幅。\\ は円記号に見える） */
#else
    "/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf",        /* IPA ゴシック（等幅）。apt install fonts-ipafont-gothic */
    "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
#endif
    NULL
};

static const lv_font_t *font_from_file(const char *path, int px)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    lv_font_t *out = NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && (unsigned long)size <= FONT_MAX_BYTES) {
        void *data = malloc((size_t)size);
        if (data && fread(data, 1, (size_t)size, f) == (size_t)size)
            out = lv_tiny_ttf_create_data(data, (size_t)size, px);
        if (!out)
            free(data);     /* 読めたら、中身はフォントが使い続ける */
    }
    fclose(f);
    return out;
}

static void load_font(void)
{
    if (opt.font && *opt.font) {
        font = font_from_file(opt.font, opt.font_px);
        if (!font)
            fprintf(stderr, "term: font %s could not be read\n", opt.font);
    }
    for (int i = 0; !font && font_candidates[i]; i++) {
        font = font_from_file(font_candidates[i], opt.font_px);
        if (font)
            fprintf(stderr, "term: font %s\n", font_candidates[i]);
    }
    if (!font) {
        /* 日本語のフォントがない：ドットの字（ASCII だけ） */
        fprintf(stderr, "term: no Japanese font found (Japanese text will not show). "
                        "Install fonts-ipafont-gothic or pass --font\n");
        fonts_init();
        fonts_set_pixel(true);
        font = &ui_font_20;
    }
    cell_w = lv_font_get_glyph_width(font, 'M', 0);
    cell_h = lv_font_get_line_height(font);
    if (cell_w < 4)
        cell_w = 4;
    if (cell_h < 6)
        cell_h = 6;
    mono = true;
    for (const char *p = " .iW|@_"; *p; p++)
        if (lv_font_get_glyph_width(font, (uint32_t)*p, 0) != (uint32_t)cell_w)
            mono = false;
}

/* ---- 罫線とブロック ---- */

static void fill(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t color, lv_opa_t opa)
{
    if (x2 < x1 || y2 < y1)
        return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    d.radius = 0;
    lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(layer, &d, &a);
}

/* U+2500〜U+257F：上・下・左・右の線（0 なし、1 細い、2 太い、3 二重） */
static const char box_arms[128][5] = {
    "0011", "0022", "1100", "2200", "0011", "0022", "1100", "2200", "0011", "0022", "1100", "2200",
    "0101", "0102", "0201", "0202", "0110", "0120", "0210", "0220", "1001", "1002", "2001", "2002",
    "1010", "1020", "2010", "2020", "1101", "1102", "2101", "1201", "2201", "2102", "1202", "2202",
    "1110", "1120", "2110", "1210", "2210", "2120", "1220", "2220", "0111", "0121", "0112", "0122",
    "0211", "0221", "0212", "0222", "1011", "1021", "1012", "1022", "2011", "2021", "2012", "2022",
    "1111", "1121", "1112", "1122", "2111", "1211", "2211", "2121", "2112", "1221", "1212", "2122",
    "1222", "2221", "2212", "2222", "0011", "0022", "1100", "2200", "0033", "3300", "0103", "0301",
    "0303", "0130", "0310", "0330", "1003", "3001", "3003", "1030", "3010", "3030", "1103", "3301",
    "3303", "1130", "3310", "3330", "0133", "0311", "0333", "1033", "3011", "3033", "1133", "3311",
    "3333", "0101", "0110", "1010", "1001", "", "", "", "0010", "1000", "0001", "0100",
    "0020", "2000", "0002", "0200", "0012", "1200", "0021", "2100",
};

static bool is_drawn_glyph(uint32_t cp)
{
    return (cp >= 0x2500 && cp <= 0x259F && !(cp >= 0x2571 && cp <= 0x2573));
}

static int weight_px(int w, int light)
{
    return w == 0 ? 0 : w == 1 ? light : light * 3;
}

/* 線（横なら y の帯、縦なら x の帯）。二重は、太い線の帯の上下（左右）に細い線を 2 本 */
static void arm(lv_layer_t *layer, bool horiz, int from, int to, int center, int weight, int light, uint32_t color)
{
    int t = weight_px(weight, light);
    int a = center - t / 2;
    if (weight == 3) {
        if (horiz) {
            fill(layer, from, a, to, a + light - 1, color, LV_OPA_COVER);
            fill(layer, from, a + 2 * light, to, a + 3 * light - 1, color, LV_OPA_COVER);
        } else {
            fill(layer, a, from, a + light - 1, to, color, LV_OPA_COVER);
            fill(layer, a + 2 * light, from, a + 3 * light - 1, to, color, LV_OPA_COVER);
        }
        return;
    }
    if (horiz)
        fill(layer, from, a, to, a + t - 1, color, LV_OPA_COVER);
    else
        fill(layer, a, from, a + t - 1, to, color, LV_OPA_COVER);
}

static void draw_box(lv_layer_t *layer, uint32_t cp, int x, int y, uint32_t color)
{
    const int w = cell_w, h = cell_h;
    const int x2 = x + w - 1, y2 = y + h - 1;
    if (cp >= 0x2580) {
        int k = (int)(cp - 0x2580);
        if (cp == 0x2580) {
            fill(layer, x, y, x2, y + h / 2 - 1, color, LV_OPA_COVER);
        } else if (cp <= 0x2588) {
            fill(layer, x, y2 - h * k / 8 + 1, x2, y2, color, LV_OPA_COVER);
        } else if (cp <= 0x258F) {
            fill(layer, x, y, x + w * (0x2590 - (int)cp) / 8 - 1, y2, color, LV_OPA_COVER);
        } else if (cp == 0x2590) {
            fill(layer, x + w / 2, y, x2, y2, color, LV_OPA_COVER);
        } else if (cp <= 0x2593) {
            fill(layer, x, y, x2, y2, color, (lv_opa_t)(64 * (cp - 0x2590)));
        } else if (cp == 0x2594) {
            fill(layer, x, y, x2, y + h / 8 - 1, color, LV_OPA_COVER);
        } else if (cp == 0x2595) {
            fill(layer, x2 - w / 8 + 1, y, x2, y2, color, LV_OPA_COVER);
        } else {
            static const uint8_t quads[10] = { 4, 8, 1, 13, 9, 7, 11, 2, 6, 14 };
            uint8_t q = quads[cp - 0x2596];
            int mx = x + w / 2, my = y + h / 2;
            if (q & 1) fill(layer, x, y, mx - 1, my - 1, color, LV_OPA_COVER);
            if (q & 2) fill(layer, mx, y, x2, my - 1, color, LV_OPA_COVER);
            if (q & 4) fill(layer, x, my, mx - 1, y2, color, LV_OPA_COVER);
            if (q & 8) fill(layer, mx, my, x2, y2, color, LV_OPA_COVER);
        }
        return;
    }
    const char *s = box_arms[cp - 0x2500];
    int up = s[0] - '0', down = s[1] - '0', left = s[2] - '0', right = s[3] - '0';
    int light = cell_w >= 16 ? 2 : 1;
    int cx = x + w / 2, cy = y + h / 2;
    /* 縦の線の帯と横の線の帯：角で線がつながるように、横の線は縦の帯の向こう端まで伸ばす */
    int vt_t = weight_px(up > down ? up : down, light);
    int hz_t = weight_px(left > right ? left : right, light);
    int vx1 = cx - vt_t / 2, vx2 = vx1 + vt_t - 1;
    int hy1 = cy - hz_t / 2, hy2 = hy1 + hz_t - 1;
    if (!vt_t)
        vx1 = vx2 = cx;
    if (!hz_t)
        hy1 = hy2 = cy;
    if (left)
        arm(layer, true, x, (up || down) ? vx2 : cx, cy, left, light, color);
    if (right)
        arm(layer, true, (up || down) ? vx1 : cx, x2, cy, right, light, color);
    if (up)
        arm(layer, false, y, (left || right) ? hy2 : cy, cx, up, light, color);
    if (down)
        arm(layer, false, (left || right) ? hy1 : cy, y2, cx, down, light, color);
}

/* ---- 描く ---- */

static int put_utf8(uint32_t cp, char *out)
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static void text(lv_layer_t *layer, const char *s, int x, int y, int width, uint32_t color, bool bold)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = font;
    d.color = lv_color_hex(color);
    d.text = s;
    d.text_local = 1;
    d.flag = LV_TEXT_FLAG_EXPAND;
    lv_area_t a = { x, y, x + width + cell_w, y + cell_h - 1 };
    lv_draw_label(layer, &d, &a);
    if (bold) {     /* 太字：1 px ずらして重ねる */
        lv_area_move(&a, 1, 0);
        lv_draw_label(layer, &d, &a);
    }
}

static void lines_under(lv_layer_t *layer, uint32_t attrs, int x, int y, int width, uint32_t color)
{
    if (attrs & VT_ATTR_UNDER)
        fill(layer, x, y + cell_h - 2, x + width - 1, y + cell_h - 2, color, LV_OPA_COVER);
    if (attrs & VT_ATTR_STRIKE)
        fill(layer, x, y + cell_h / 2, x + width - 1, y + cell_h / 2, color, LV_OPA_COVER);
}

static void draw_row(lv_layer_t *layer, int r)
{
    const vt_cell_t *line = vt_line(vt, r - view_off);
    if (!line)
        return;
    const int y = grid_y + r * cell_h;
    int cx = -1, cy = -1;
    bool cvis = false;
    vt_cursor(vt, &cx, &cy, &cvis);
    const bool cursor_here = view_off == 0 && cvis && cy == r && !ended;

    /* 地の色：同じ色の続きを 1 つの四角に */
    int run_x = 0;
    uint32_t run_bg = color_bg;
    for (int x = 0; x <= cols; x++) {
        uint32_t fg = 0, bg = color_bg;
        if (x < cols) {
            cell_colors(&line[x], &fg, &bg);
            if (cursor_here && (x == cx || (x == cx + 1 && (VT_ATTRS(line[cx].ch) & VT_ATTR_WIDE))))
                bg = color_cursor;
        }
        if (x == cols || bg != run_bg) {
            if (run_bg != color_bg)
                fill(layer, grid_x + run_x * cell_w, y, grid_x + x * cell_w - 1, y + cell_h - 1, run_bg, LV_OPA_COVER);
            run_x = x;
            run_bg = bg;
        }
    }

    /* 字：同じ色と飾りの、続いた半角の字を 1 回で */
    char buf[1024];
    int len = 0, start = 0;
    uint32_t run_fg = 0, run_attrs = 0;
    for (int x = 0; x <= cols; x++) {
        uint32_t cp = 0, attrs = 0, fg = 0, bg = 0;
        bool plain = false;
        if (x < cols) {
            const vt_cell_t *c = &line[x];
            cp = VT_CP(c->ch);
            attrs = VT_ATTRS(c->ch);
            cell_colors(c, &fg, &bg);
            if (cursor_here && (x == cx || (x == cx + 1 && (attrs & VT_ATTR_TAIL))))
                fg = color_bg;
            plain = !(attrs & (VT_ATTR_WIDE | VT_ATTR_TAIL)) && !is_drawn_glyph(cp) && mono
                    && (cp < 0x80 || lv_font_get_glyph_width(font, cp, 0) == (uint32_t)cell_w);
        }
        uint32_t look = attrs & (VT_ATTR_BOLD | VT_ATTR_UNDER | VT_ATTR_STRIKE);
        if (len > 0 && (!plain || fg != run_fg || look != run_attrs || len > (int)sizeof buf - 8)) {
            buf[len] = '\0';
            text(layer, buf, grid_x + start * cell_w, y, (x - start) * cell_w, run_fg, run_attrs & VT_ATTR_BOLD);
            lines_under(layer, run_attrs, grid_x + start * cell_w, y, (x - start) * cell_w, run_fg);
            len = 0;
        }
        if (x == cols)
            break;
        if (plain) {
            if (len == 0) {
                start = x;
                run_fg = fg;
                run_attrs = look;
            }
            len += put_utf8(cp ? cp : ' ', buf + len);
            continue;
        }
        if (attrs & VT_ATTR_TAIL)
            continue;
        int px = grid_x + x * cell_w;
        int width = (attrs & VT_ATTR_WIDE) ? 2 * cell_w : cell_w;
        if (is_drawn_glyph(cp)) {
            draw_box(layer, cp, px, y, fg);
        } else if (cp > ' ') {
            /* 全角の字や、幅の違う字：セルの真ん中に */
            char one[8];
            one[put_utf8(cp, one)] = '\0';
            int adv = (int)lv_font_get_glyph_width(font, cp, 0);
            text(layer, one, px + (width - adv) / 2, y, width, fg, attrs & VT_ATTR_BOLD);
        }
        lines_under(layer, attrs, px, y, width, fg);
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_area_t *clip = &layer->_clip_area;
    int r0 = (clip->y1 - grid_y) / cell_h;
    int r1 = (clip->y2 - grid_y) / cell_h;
    if (r0 < 0)
        r0 = 0;
    if (r1 > rows - 1)
        r1 = rows - 1;
    for (int r = r0; r <= r1; r++)
        draw_row(layer, r);
}

/* ---- 描き直し ---- */

static void invalidate_rows(int r0, int r1)
{
    lv_area_t a = { 0, grid_y + r0 * cell_h, SCREEN_W - 1, grid_y + (r1 + 1) * cell_h - 1 };
    lv_obj_invalidate_area(grid, &a);
}

static void update_badge(void)
{
    if (ended) {
        lv_label_set_text(badge, started ? "Shell ended - press any key" : "Cannot start the shell - press any key");
        lv_obj_set_hidden(badge, false);
    } else if (view_off > 0) {
        lv_label_set_text_fmt(badge, "Scrollback  -%d / %d    Shift+PgDn", view_off, vt_scrollback_count(vt));
        lv_obj_set_hidden(badge, false);
    } else {
        lv_obj_set_hidden(badge, true);
    }
}

static void set_view(int off)
{
    int max = vt_scrollback_count(vt);
    if (off > max)
        off = max;
    if (off < 0)
        off = 0;
    if (off == view_off)
        return;
    view_off = off;
    lv_obj_invalidate(grid);
    update_badge();
}

static void refresh(void)
{
    unsigned long sc = vt_scrolled_total(vt);
    if (view_off > 0) {
        /* 遡って見ている間に流れた行の分だけずらし、見ている行を動かさない */
        int moved = (int)(sc - last_scrolled);
        if (moved) {
            int max = vt_scrollback_count(vt);
            view_off = view_off + moved > max ? max : view_off + moved;
            lv_obj_invalidate(grid);
            update_badge();
        }
    }
    last_scrolled = sc;
    if (view_off == 0) {
        for (int r = 0; r < rows; r++) {
            if (!vt_dirty(vt, r))
                continue;
            int r1 = r;
            while (r1 + 1 < rows && vt_dirty(vt, r1 + 1))
                r1++;
            invalidate_rows(r, r1);
            r = r1;
        }
    }
    vt_clear_dirty(vt);
    int cx, cy;
    bool cvis;
    vt_cursor(vt, &cx, &cy, &cvis);
    if (cx != last_cx || cy != last_cy || cvis != last_cvis) {
        if (last_cy >= 0 && last_cy < rows)
            invalidate_rows(last_cy, last_cy);
        invalidate_rows(cy, cy);
        last_cx = cx;
        last_cy = cy;
        last_cvis = cvis;
    }
}

/* ---- キー ---- */

static void send_to_shell(const char *s, size_t n)
{
    if (n && !opt.demo)
        pty_write(s, n);
}

static void on_key(uint32_t k)
{
    if (ended) {
        if (opt.quit)
            opt.quit();
        return;
    }
    uint32_t key = KEYS_KEY(k);
    bool shift = (k & KEYS_SHIFT) != 0, ctrl = (k & KEYS_CTRL) != 0;

    /* アプリの中で使うキー */
    if (shift && !ctrl && (key == KEYS_PGUP || key == KEYS_PGDN)) {
        set_view(view_off + (key == KEYS_PGUP ? 1 : -1) * (rows - 1));
        return;
    }
    if (ctrl && shift && key == 'q') {
        if (opt.quit)
            opt.quit();
        return;
    }

    uint32_t vk;
    switch (key) {
    case KEYS_ENTER:     vk = VT_KEY_ENTER; break;
    case KEYS_BACKSPACE: vk = VT_KEY_BACKSPACE; break;
    case KEYS_TAB:       vk = VT_KEY_TAB; break;
    case KEYS_ESC:       vk = VT_KEY_ESC; break;
    case KEYS_UP:        vk = VT_KEY_UP; break;
    case KEYS_DOWN:      vk = VT_KEY_DOWN; break;
    case KEYS_LEFT:      vk = VT_KEY_LEFT; break;
    case KEYS_RIGHT:     vk = VT_KEY_RIGHT; break;
    case KEYS_HOME:      vk = VT_KEY_HOME; break;
    case KEYS_END:       vk = VT_KEY_END; break;
    case KEYS_PGUP:      vk = VT_KEY_PGUP; break;
    case KEYS_PGDN:      vk = VT_KEY_PGDN; break;
    case KEYS_DELETE:    vk = VT_KEY_DELETE; break;
    default:
        if (key < 0x20 || key > 0x7E)
            return;
        vk = key;
        break;
    }
    /* 字のキーに Shift は付いてこない（Shift を反映した字が届く）。Ctrl のときは付くが、制御文字には関係ない */
    int mods = (ctrl ? VT_MOD_CTRL : 0) | (shift && vk >= VT_KEY_ENTER ? VT_MOD_SHIFT : 0);
    char out[16];
    size_t n = vt_encode_key(vt, vk, mods, out);
    if (n) {
        set_view(0);
        send_to_shell(out, n);
    }
}

/* ---- 指でなぞって遡る ---- */

static void touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev)
        return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        dragging = true;
        drag_start_y = p.y;
        drag_start_off = view_off;
    } else if (code == LV_EVENT_PRESSING && dragging) {
        /* 指を下へ動かすと、上の（古い）行が出てくる */
        set_view(drag_start_off + (p.y - drag_start_y) / cell_h);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        dragging = false;
    }
}

/* ---- 作る ---- */

static void reply_cb(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    send_to_shell(data, len);
}

void term_view_create(lv_obj_t *screen, const term_options_t *o)
{
    opt = *o;
    if (opt.font_px < 8)
        opt.font_px = 8;
    if (opt.scrollback < 0)
        opt.scrollback = 0;

    const skin_colors_t *skin = skin_colors(opt.look);
    if (skin) {
        color_bg = skin->ground;
        color_fg = skin->text;
        color_cursor = skin->heading ? skin->heading : skin->text;
    } else {
        color_bg = 0x101215;
        color_fg = 0xd8d8d8;
        color_cursor = 0xd8d8d8;
    }

    load_font();
    cols = SCREEN_W / cell_w;
    rows = SCREEN_H / cell_h;
    grid_x = (SCREEN_W - cols * cell_w) / 2;
    grid_y = (SCREEN_H - rows * cell_h) / 2;
    fprintf(stderr, "term: %d x %d cells of %d x %d px%s\n", cols, rows, cell_w, cell_h,
            mono ? "" : " (not monospaced: drawing one letter at a time)");

    vt = vt_new(cols, rows, opt.scrollback, reply_cb, NULL);
    if (!vt) {
        fprintf(stderr, "term: out of memory\n");
        exit(1);
    }

    lv_obj_set_style_bg_color(screen, lv_color_hex(color_bg), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(screen, false);

    grid = lv_obj_create(screen);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, SCREEN_W, SCREEN_H);
    lv_obj_set_pos(grid, 0, 0);
    lv_obj_set_scrollable(grid, false);
    lv_obj_set_clickable(grid, true);
    lv_obj_add_event_cb(grid, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(grid, touch_cb, LV_EVENT_ALL, NULL);

    badge = lv_label_create(screen);
    lv_obj_set_style_text_font(badge, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(badge, lv_color_hex(color_bg), 0);
    lv_obj_set_style_bg_color(badge, lv_color_hex(color_cursor), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(badge, 10, 0);
    lv_obj_set_style_pad_ver(badge, 4, 0);
    lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, -8, 8);
    lv_obj_set_hidden(badge, true);

    keys_source_open(lv_display_get_default(), on_key);
    keys_source_set_editor(true);
    keys_source_enable(true);

    if (!opt.demo) {
        started = pty_start(opt.shell, cols, rows);
        if (!started) {
            ended = true;
            update_badge();
        }
    }
}

void term_view_feed(const char *data, size_t len)
{
    vt_write(vt, data, len);
    refresh();
}

void term_view_type(const char *data, size_t len)
{
    send_to_shell(data, len);
}

void term_view_scroll(int lines)
{
    set_view(view_off + lines);
}

void term_view_poll(void)
{
    keys_source_poll();
    if (!opt.demo && started && !ended) {
        static char buf[16384];
        size_t total = 0, n = 0;
        while (total < READ_MAX && (n = pty_read(buf, sizeof buf)) > 0) {
            vt_write(vt, buf, n);
            total += n;
        }
        if (n == 0 && pty_exited()) {
            /* シェルが終わった（exit）：アプリも終える */
            ended = true;
            if (opt.quit)
                opt.quit();
        }
    }
    refresh();
}

void term_view_close(void)
{
    if (started)
        pty_stop();
    keys_source_enable(false);
}
