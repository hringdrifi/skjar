/*
 * skjar-write の表示：フォント、行の折り返し、描画、タッチ。
 *
 * 文章は LVGL のラベルに任せず、自分で折り返して、見えている行だけを描く（見出しの大きさや太字が
 * 混ざる文章で、カーソルと選択の位置を自分で決めるため）。字の幅は LVGL のフォントに聞き、
 * 字ごとに覚えておく。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "editor_priv.h"
#include "editor.h"
#include "keys_source.h"

#define HIDDEN 0x40
#include "markdown.h"

#define FONT_MAX_BYTES  (40u * 1024u * 1024u)
#define UI_PX           20
#define TAP_SLOP        12      /* これより指が動いたら、叩いたのではなく、なぞった */
#define CANDS_PER_PAGE  9

/* ---- フォント ---- */

static const char *const font_candidates[] = {
#if defined(_WIN32)
    "C:\\Windows\\Fonts\\BIZ-UDGothicR.ttc",
    "C:\\Windows\\Fonts\\YuGothM.ttc",
    "C:\\Windows\\Fonts\\meiryo.ttc",
#else
    "/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf",        /* apt install fonts-ipafont-gothic */
    "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",    /* apt install fonts-noto-cjk */
#endif
    NULL
};

/* Montserrat（日本語のフォントがないとき、フォントにない記号）。字の幅を字ごとに覚えるので、
 * 隣の字で幅が変わるカーニングは切った写しを使う */
static lv_font_t mont[4];

static void make_montserrat(void)
{
    mont[0] = lv_font_montserrat_14;
    mont[1] = lv_font_montserrat_20;
    mont[2] = lv_font_montserrat_28;
    mont[3] = lv_font_montserrat_40;
    for (int i = 0; i < 4; i++)
        mont[i].kerning = LV_FONT_KERNING_NONE;
}

/* フォントのファイルを丸ごと読んで、大きさごとの Tiny TTF のフォントにする（skjar-agent と同じやり方）。
 * 読んだ中身はフォントが使い続けるので解放しない */
static bool fonts_from_file(const char *path, int body_px)
{
    char *data = NULL;
    size_t size = 0;
    if (!file_read_all(path, &data, &size, FONT_MAX_BYTES) || size == 0) {
        free(data);
        return false;
    }
    const int px[F_COUNT] = { body_px, body_px + 4, body_px + 8, body_px + 14, UI_PX };
    const lv_font_t *fallback[F_COUNT] = { &mont[1], &mont[2], &mont[2], &mont[3], &mont[1] };
    lv_font_t *made[F_COUNT];
    for (int i = 0; i < F_COUNT; i++) {
        made[i] = lv_tiny_ttf_create_data_ex(data, size, px[i], LV_FONT_KERNING_NONE, i == F_BODY ? 1024 : 256);
        if (!made[i]) {
            for (int j = 0; j < i; j++)
                lv_tiny_ttf_destroy(made[j]);
            free(data);
            return false;
        }
        made[i]->fallback = fallback[i];
    }
    for (int i = 0; i < F_COUNT; i++)
        E.font[i] = made[i];
    return true;
}

static void load_fonts(const char *path, int body_px)
{
    make_montserrat();
    E.font[F_BODY] = &mont[1];
    E.font[F_H3] = &mont[2];
    E.font[F_H2] = &mont[2];
    E.font[F_H1] = &mont[3];
    E.font[F_UI] = &mont[1];
    bool ok = false;
    if (path) {
        ok = fonts_from_file(path, body_px);
        if (!ok)
            fprintf(stderr, "write: font %s could not be read\n", path);
    } else {
        for (int i = 0; font_candidates[i] && !ok; i++) {
            ok = fonts_from_file(font_candidates[i], body_px);
            if (ok)
                fprintf(stderr, "write: font %s\n", font_candidates[i]);
        }
        if (!ok)
            fprintf(stderr, "write: no Japanese font found (Japanese text will not show). "
                            "Install fonts-ipafont-gothic or pass --font\n");
    }
    for (int i = 0; i < F_COUNT; i++) {
        int h = lv_font_get_line_height(E.font[i]);
        E.line_h[i] = i == F_UI ? h : h + h * 2 / 5;
    }
}

/* ---- 字の幅 ---- */

#define ADV_SLOTS 4096
static struct {
    uint32_t key;       /* 字 ＋ 1（0 は空き） */
    uint16_t w;
} adv_cache[F_COUNT][ADV_SLOTS];

static int glyph_w(int f, unsigned cp)
{
    if (cp == '\t')
        return 4 * glyph_w(f, ' ');
    unsigned slot = (cp * 2654435761u) >> 20;     /* 12 ビット */
    if (adv_cache[f][slot].key == cp + 1)
        return adv_cache[f][slot].w;
    int w = lv_font_get_glyph_width(E.font[f], cp, 0);
    if (w <= 0 && cp != ' ')
        w = glyph_w(f, ' ');    /* フォントにない字：空白の幅を空ける */
    adv_cache[f][slot].key = cp + 1;
    adv_cache[f][slot].w = (uint16_t)w;
    return w;
}

static bool is_heading(int kind)
{
    return kind == MD_H1 || kind == MD_H2 || kind == MD_H3;
}

/* 太字は 1 ピクセルずらして 2 度描くので、幅も 1 ピクセル広い */
static int char_w(int f, unsigned cp, uint8_t st, bool bold_line)
{
    if (st & HIDDEN) return 0;
    return glyph_w(f, cp) + ((bold_line || (st & MD_BOLD)) ? 1 : 0);
}

int layout_text_width(int font, const char *s, size_t len)
{
    int w = 0;
    size_t i = 0;
    while (i < len) {
        unsigned cp;
        i += (size_t)utf8_decode(s + i, len - i, &cp);
        w += glyph_w(font, cp);
    }
    return w;
}

/* ---- 折り返し ---- */

static char bar_comp[COMPOSE_MAX];      /* 入力欄に出す、入力中の文字 */
static size_t bar_comp_len;
static size_t bar_focus_at, bar_focus_len;

static bool reserve_disp(size_t need)
{
    if (need + 1 <= E.disp_cap)
        return true;
    size_t cap = E.disp_cap ? E.disp_cap : 4096;
    while (cap < need + 1)
        cap *= 2;
    char *d = realloc(E.disp, cap);
    if (d)
        E.disp = d;
    uint8_t *s = realloc(E.style, cap);
    if (s)
        E.style = s;
    if (!d || !s)
        return false;
    E.disp_cap = cap;
    return true;
}

static void add_line(size_t start, size_t end, int32_t *y, int h, int x, int kind, int font, bool first,
                     int marker_len)
{
    if (E.line_count == E.line_cap) {
        int cap = E.line_cap ? E.line_cap * 2 : 256;
        vline_t *p = realloc(E.lines, sizeof *p * (size_t)cap);
        if (!p)
            return;
        E.lines = p;
        E.line_cap = cap;
    }
    vline_t *v = &E.lines[E.line_count++];
    v->start = (uint32_t)start;
    v->end = (uint32_t)end;
    v->y = *y;
    v->h = h;
    v->x = (int16_t)x;
    v->kind = (uint8_t)kind;
    v->font = (uint8_t)font;
    v->first = first;
    v->marker_len = (uint16_t)(first ? marker_len : 0);
    *y += h;
}

/* 行の終わりにはみ出してよい字（行の頭に来ないようにする句読点や閉じかっこ、空白） */
static bool may_hang(unsigned cp)
{
    static const unsigned set[] = { ' ', ',', '.', 0x3001, 0x3002, 0xFF0C, 0xFF0E, 0x300D, 0x300F, 0xFF09,
                                    0x3011, 0xFF01, 0xFF1F, 0x30FC, 0x30FB, ')', ']', '!', '?' };
    for (size_t i = 0; i < sizeof set / sizeof set[0]; i++) {
        if (set[i] == cp)
            return true;
    }
    return false;
}

static void layout_paragraph(size_t ls, size_t le, bool *in_code, int32_t *y)
{
    const char *s = E.disp + ls;
    size_t n = le - ls;
    uint8_t *st = E.style + ls;
    md_line_t ml = md_classify(s, n, *in_code);
    if (ml.kind == MD_FENCE)
        *in_code = !*in_code;
    if (ml.kind == MD_CODE) {
        memset(st, 0, n);
    } else if (ml.kind == MD_FENCE || ml.kind == MD_RULE) {
        memset(st, MD_MARK, n);
    } else {
        md_inline(s, n, (size_t)ml.marker_len, st);
        memset(st, MD_MARK, (size_t)ml.marker_len);
    }
    if (E.preview) {
        for (size_t i = 0; i < n; i++)
            if ((st[i] & MD_MARK) && (i >= (size_t)ml.marker_len ||
                (ml.kind != MD_BULLET && ml.kind != MD_NUMBER)))
                st[i] |= HIDDEN;
    }
    int font = ml.kind == MD_H1 ? F_H1 : ml.kind == MD_H2 ? F_H2 : ml.kind == MD_H3 ? F_H3 : F_BODY;
    bool bold = is_heading(ml.kind);
    int h = E.line_h[font] + (bold && ls > 0 ? 10 : 0);
    int col_w = VIEW_W - 2 * PAD_X;

    /* 箇条書きと引用の 2 行目からは、記号の幅だけ下げる */
    int hang = 0;
    if (ml.marker_len && !bold) {
        hang = layout_text_width(font, s, (size_t)ml.marker_len);
        if (hang > col_w / 2)
            hang = 0;
    }

    size_t pos = ls;
    size_t start = ls;
    size_t brk = 0;
    int x = 0;
    int avail = col_w;
    bool first = true;
    while (pos < le) {
        unsigned cp;
        int used = utf8_decode(E.disp + pos, le - pos, &cp);
        int w = char_w(font, cp, st[pos - ls], bold);
        if (x + w > avail && pos > start && !may_hang(cp)) {
            size_t cut = pos;
            if (cp < 0x80 && brk > start)
                cut = brk;      /* 英単語の途中では切らない */
            add_line(start, cut, y, first ? h : E.line_h[font], first ? 0 : hang, ml.kind, font, first,
                     ml.marker_len);
            first = false;
            start = pos = cut;
            x = 0;
            avail = col_w - hang;
            brk = 0;
            continue;
        }
        x += w;
        pos += (size_t)used;
        if (cp == ' ' || cp >= 0x2E80)
            brk = pos;
    }
    add_line(start, le, y, first ? h : E.line_h[font], first ? 0 : hang, ml.kind, font, first, ml.marker_len);
}

static void clamp_scroll(void)
{
    int32_t max = E.content_h - layout_view_h();
    if (E.scroll_y > max)
        E.scroll_y = max;
    if (E.scroll_y < 0)
        E.scroll_y = 0;
}

static int table_row(lv_layer_t *layer, const char *s, size_t n, bool header, int left, int top, int height);

void layout_update(const char *composing, size_t composing_len, size_t focus_off, size_t focus_len)
{
    if (composing_len >= COMPOSE_MAX)
        composing_len = 0;
    bool in_bar = E.mode != MODE_EDIT;
    size_t doc_comp = in_bar ? 0 : composing_len;
    bar_comp_len = in_bar ? composing_len : 0;
    memcpy(bar_comp, composing, bar_comp_len);
    bar_focus_at = focus_off;
    bar_focus_len = in_bar ? focus_len : 0;

    if (!reserve_disp(E.doc.len + doc_comp))
        return;
    size_t at = E.cursor > E.doc.len ? E.doc.len : E.cursor;
    memcpy(E.disp, E.doc.data, at);
    memcpy(E.disp + at, composing, doc_comp);
    memcpy(E.disp + at + doc_comp, E.doc.data + at, E.doc.len - at);
    E.disp_len = E.doc.len + doc_comp;
    E.disp[E.disp_len] = '\0';
    E.comp_at = at;
    E.comp_len = doc_comp;
    E.focus_at = at + focus_off;
    E.focus_len = in_bar ? 0 : focus_len;

    E.line_count = 0;
    int columns = 0;
    int32_t y = 0;
    bool in_code = false;
    size_t pos = 0;
    for (;;) {
        const char *nl = memchr(E.disp + pos, '\n', E.disp_len - pos);
        size_t le = nl ? (size_t)(nl - E.disp) : E.disp_len;
        int kind = MD_PARA;
        if (E.preview && !in_code && E.disp[pos] == '|') {
            md_cell_t cells[MD_COLS];
            int count = md_cells(E.disp + pos, le - pos, cells, false);
            if (count && count == columns) {
                kind = MD_TABLE_ROW;
            } else if (count && nl) {
                size_t next = le + 1;
                const char *end = memchr(E.disp + next, '\n', E.disp_len - next);
                size_t stop = end ? (size_t)(end - E.disp) : E.disp_len;
                if (md_cells(E.disp + next, stop - next, cells, true) == count) {
                    kind = MD_TABLE_HEAD;
                    columns = count;
                    nl = end;
                }
            }
        }
        if (kind == MD_PARA) {
            columns = 0;
            layout_paragraph(pos, le, &in_code, &y);
        } else {
            int h = table_row(NULL, E.disp + pos, le - pos, kind == MD_TABLE_HEAD, 0, 0, 0);
            memset(E.style + pos, 0, le - pos);
            add_line(pos, le, &y, h, 0, kind, F_BODY, true, 0);
            if (nl) le = (size_t)(nl - E.disp);
        }
        if (!nl)
            break;
        pos = le + 1;
    }
    E.content_h = y;
    clamp_scroll();
    lv_obj_invalidate(E.canvas);
}

int layout_view_h(void)
{
    int h = SCREEN_H - 2 * PAD_Y;
    if (E.mode == MODE_PROMPT || E.mode == MODE_CONFIRM)
        h -= BAR_H;
    return h;
}

int layout_line_of(size_t disp_pos, bool bias_left)
{
    int lo = 0;
    int hi = E.line_count - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (E.lines[mid].start <= disp_pos)
            lo = mid;
        else
            hi = mid - 1;
    }
    if (bias_left && lo > 0 && E.lines[lo].start == disp_pos && !E.lines[lo].first)
        lo--;
    return lo;
}

int layout_x_of(int line, size_t disp_pos)
{
    const vline_t *v = &E.lines[line];
    bool bold = is_heading(v->kind);
    int x = PAD_X + v->x;
    size_t pos = v->start;
    while (pos < v->end && pos < disp_pos) {
        unsigned cp;
        int used = utf8_decode(E.disp + pos, v->end - pos, &cp);
        x += char_w(v->font, cp, E.style[pos], bold);
        pos += (size_t)used;
    }
    return x;
}

size_t layout_pos_at(int line, int x)
{
    const vline_t *v = &E.lines[line];
    bool bold = is_heading(v->kind);
    int at = PAD_X + v->x;
    size_t pos = v->start;
    while (pos < v->end) {
        unsigned cp;
        int used = utf8_decode(E.disp + pos, v->end - pos, &cp);
        int w = char_w(v->font, cp, E.style[pos], bold);
        if (x < at + w / 2)
            break;
        at += w;
        pos += (size_t)used;
    }
    return pos;
}

int layout_line_at_y(int y)
{
    int lo = 0;
    int hi = E.line_count - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (E.lines[mid].y <= y)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

size_t layout_cursor_disp(void)
{
    return E.cursor + E.comp_len;
}

size_t layout_disp_to_doc(size_t disp_pos)
{
    if (disp_pos <= E.comp_at)
        return disp_pos;
    if (disp_pos < E.comp_at + E.comp_len)
        return E.comp_at;
    return disp_pos - E.comp_len;
}

void layout_show_cursor(void)
{
    if (E.line_count == 0)
        return;
    const vline_t *v = &E.lines[layout_line_of(layout_cursor_disp(), E.bias_left)];
    int view = layout_view_h();
    if (v->y < E.scroll_y)
        E.scroll_y = v->y;
    else if (v->y + v->h > E.scroll_y + view)
        E.scroll_y = v->y + v->h - view;
    clamp_scroll();
    lv_obj_invalidate(E.canvas);
}

void layout_scroll_by(int dy)
{
    E.scroll_y += dy;
    clamp_scroll();
    lv_obj_invalidate(E.canvas);
}

/* ---- 描画 ---- */

static void fill(lv_layer_t *layer, int x, int y, int w, int h, lv_color_t color, int radius)
{
    if (w <= 0 || h <= 0)
        return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = color;
    d.bg_opa = LV_OPA_COVER;
    d.radius = radius;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };
    lv_draw_rect(layer, &d, &a);
}

static void text_out(lv_layer_t *layer, int font, lv_color_t color, int x, int y, const char *s, size_t len,
                     bool bold)
{
    if (len == 0)
        return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = E.font[font];
    d.color = color;
    d.text = s;
    d.text_length = (uint32_t)len;
    d.text_local = 1;
    d.flag = LV_TEXT_FLAG_EXPAND;
    d.letter_space = bold ? 1 : 0;
    lv_area_t a = { x, y, x + 8000, y + lv_font_get_line_height(E.font[font]) };
    lv_draw_label(layer, &d, &a);
    if (bold) {
        a.x1++;
        a.x2++;
        lv_draw_label(layer, &d, &a);
    }
}

/* 計測と描画で同じ折り返しを使う。長いセルは行の高さを広げる。 */
static int table_row(lv_layer_t *layer, const char *s, size_t n, bool header, int left, int top, int height)
{
    md_cell_t cells[MD_COLS];
    int count = md_cells(s, n, cells, false);
    if (!count) return E.line_h[F_BODY];
    int width = (VIEW_W - 2 * PAD_X) / count;
    int line_h = E.line_h[F_BODY], rows = 1;
    for (int c = 0; c < count; c++) {
        int x = left + c * width;
        if (layer)
            fill(layer, x, top, width - 2, height - 2, header ? COLOR_SELECT : COLOR_CODE_BG, 2);
        int row = 0, w = 0;
        size_t start = cells[c].start, end = cells[c].end;
        for (size_t pos = start; ; ) {
            unsigned cp = 0;
            int len = pos < end ? utf8_decode(s + pos, end - pos, &cp) : 0;
            int advance = len ? char_w(F_BODY, cp, 0, header) : 0;
            if (!len || w + advance > width - 28) {
                int y = top + 5 + row * line_h;
                if (layer && y + line_h >= 0 && y < SCREEN_H)
                    text_out(layer, F_BODY, header ? COLOR_HEAD : COLOR_TEXT, x + 14, y, s + start, pos - start, header);
                row++;
                if (!len) break;
                start = pos;
                w = 0;
            }
            w += advance;
            pos += (size_t)len;
        }
        if (row > rows) rows = row;
    }
    return rows * line_h + 6;
}

/* 入力欄など、1 色の短い文字。描いた幅を返す */
static int ui_text(lv_layer_t *layer, lv_color_t color, int x, int y, const char *s)
{
    size_t len = strlen(s);
    text_out(layer, F_UI, color, x, y, s, len, false);
    return layout_text_width(F_UI, s, len);
}

typedef struct {
    uint8_t st;
    uint8_t comp;       /* 0：文書の字、1：入力中、2：入力中で、選んでいる文節 */
    bool tab;
} run_key_t;

static lv_color_t run_color(const vline_t *v, run_key_t k)
{
    if (k.comp)
        return COLOR_HEAD;
    if (k.st & MD_MARK)
        return v->kind == MD_NUMBER ? COLOR_ACCENT : COLOR_DIM;
    if (v->kind == MD_CODE || (k.st & MD_CODESPAN))
        return COLOR_CODE;
    if (k.st & MD_LINK)
        return COLOR_LINK;
    if (k.st & MD_STRIKE)
        return COLOR_DIM;
    if (k.st & MD_ITALIC)
        return COLOR_ITALIC;
    if (v->kind == MD_QUOTE)
        return COLOR_QUOTE;
    if (is_heading(v->kind))
        return COLOR_HEAD;
    return COLOR_TEXT;
}

static void draw_line(lv_layer_t *layer, int index, int ox, int oy)
{
    const vline_t *v = &E.lines[index];
    int f = v->font;
    bool bold_line = is_heading(v->kind);
    int font_h = lv_font_get_line_height(E.font[f]);
    int ty = oy + (v->h - E.line_h[f]) + (E.line_h[f] - font_h) / 2;
    int left = ox + PAD_X;
    int right = ox + VIEW_W - PAD_X;

    if (v->kind == MD_TABLE_HEAD || v->kind == MD_TABLE_ROW) {
        table_row(layer, E.disp + v->start, v->end - v->start, v->kind == MD_TABLE_HEAD, left, oy, v->h);
        return;
    }
    if (v->kind == MD_CODE || v->kind == MD_FENCE)
        fill(layer, left - 14, oy, right - left + 28, v->h, COLOR_CODE_BG, 0);
    if (v->kind == MD_QUOTE)
        fill(layer, left - 16, oy + 2, 4, v->h - 4, COLOR_DIM, 2);

    /* 選択 */
    size_t sel0 = E.cursor < E.anchor ? E.cursor : E.anchor;
    size_t sel1 = E.cursor < E.anchor ? E.anchor : E.cursor;
    if (!E.preview && sel0 != sel1 && E.comp_len == 0 && sel0 <= v->end && sel1 > v->start) {
        int x0 = ox + layout_x_of(index, sel0 > v->start ? sel0 : v->start);
        int x1 = ox + layout_x_of(index, sel1 < v->end ? sel1 : v->end);
        if (sel1 > v->end)
            x1 += 10;       /* 行の終わり（改行）も選んでいる */
        fill(layer, x0, oy + 1, x1 - x0, v->h - 2, COLOR_SELECT, 0);
    }

    int x = left + v->x;
    size_t pos = v->start;

    /* 箇条書きの記号は、点に描き替える */
    if (v->first && v->kind == MD_BULLET && v->marker_len >= 2 && v->start + v->marker_len <= v->end) {
        size_t mark = v->start + v->marker_len - 2;
        int mx = ox + layout_x_of(index, mark);
        int mw = glyph_w(f, (unsigned char)E.disp[mark]);
        size_t task = md_task(E.disp + v->start, v->end - v->start);
        if (task && E.preview) {
            bool checked = E.disp[v->start + task] != ' ';
            int cy = ty + font_h / 2 - 11;
            fill(layer, mx, cy, 22, 22, checked ? COLOR_ACCENT : COLOR_DIM, 5);
            if (!checked)
                fill(layer, mx + 2, cy + 2, 18, 18, COLOR_BG, 3);
            else {
                for (int i = 0; i < 6; i++) fill(layer, mx + 3 + i, cy + 10 + i, 3, 3, COLOR_BG, 1);
                for (int i = 0; i < 10; i++) fill(layer, mx + 8 + i, cy + 15 - i, 3, 3, COLOR_BG, 1);
            }
        } else
            fill(layer, mx + mw / 2 - 4, ty + font_h / 2 - 3, 8, 8, COLOR_ACCENT, 4);
        x = ox + layout_x_of(index, v->start + v->marker_len);
        pos = v->start + v->marker_len;
        if (E.preview && task) {
            pos = v->start + task + 2;
            if (pos < v->end && E.disp[pos] == ' ') pos++;
            x = mx + 36;
        }
    }

    size_t run_start = pos;
    int run_x = x;
    run_key_t run = { 0, 0, false };
    bool have_run = false;
    for (;;) {
        run_key_t k = { 0, 0, false };
        unsigned cp = 0;
        int used = 0;
        if (pos < v->end) {
            used = utf8_decode(E.disp + pos, v->end - pos, &cp);
            k.st = E.style[pos];
            k.tab = cp == '\t';
            if (pos >= E.comp_at && pos < E.comp_at + E.comp_len)
                k.comp = (pos >= E.focus_at && pos < E.focus_at + E.focus_len) ? 2 : 1;
        }
        bool same = have_run && pos < v->end && k.st == run.st && k.comp == run.comp && k.tab == run.tab;
        if (have_run && !same) {
            /* ここまでの字を、まとめて描く */
            bool bold = bold_line || (run.st & MD_BOLD);
            lv_color_t color = run_color(v, run);
            if (!run.tab && !(run.st & HIDDEN))
                text_out(layer, f, color, run_x, ty, E.disp + run_start, pos - run_start, bold);
            if ((run.st & MD_STRIKE) && !(run.st & MD_MARK))
                fill(layer, run_x, ty + font_h / 2, x - run_x, 1, color, 0);
            if ((run.st & MD_LINK) && !(run.st & MD_MARK))
                fill(layer, run_x, ty + font_h - 2, x - run_x, 1, color, 0);
            if (run.comp == 1)
                fill(layer, run_x, ty + font_h, x - run_x, 1, COLOR_TEXT, 0);
            if (run.comp == 2)
                fill(layer, run_x, ty + font_h - 1, x - run_x, 3, COLOR_ACCENT, 0);
            have_run = false;
        }
        if (pos >= v->end)
            break;
        if (!have_run) {
            have_run = true;
            run = k;
            run_start = pos;
            run_x = x;
        }
        x += char_w(f, cp, k.st, bold_line);
        pos += (size_t)used;
    }

    /* 罫線：記号の右に線を引く */
    if (v->kind == MD_RULE)
        fill(layer, x + 12, oy + v->h / 2, right - x - 12, 2, COLOR_DIM, 0);
}

/* 候補の一覧（選んでいる文節の下か上に、横に並べる） */
/* 候補とページ送りのヒット領域は、描いた位置を使う。 */
static lv_area_t candidate_rect[CANDS_PER_PAGE + 2];
static int candidate_count;

static void draw_candidates(lv_layer_t *layer, int below_y, int above_y, int ox)
{
    const kkc_seg_t *s = &E.kkc.seg[E.kkc.focus];
    if (!s->count) return;
    int first = s->sel / CANDS_PER_PAGE * CANDS_PER_PAGE;
    int count = s->count - first;
    if (count > CANDS_PER_PAGE) count = CANDS_PER_PAGE;
    int h = 60, x = ox + 10;
    int y = below_y + h + 4 <= SCREEN_H ? below_y + 4 : above_y - h - 4;
    if (y < 0) y = 0;
    int ty = y + (h - lv_font_get_line_height(E.font[F_UI])) / 2;
    int width = (VIEW_W - 244) / count;
    fill(layer, x, y, VIEW_W - 20, h, COLOR_PANEL, 8);
    candidate_count = count;
    for (int i = 0; i < count; i++) {
        int cx = x + width * i;
        candidate_rect[i] = (lv_area_t){cx, y, cx + width - 1, y + h - 1};
        bool active = first + i == s->sel;
        fill(layer, cx + 3, y + 4, width - 6, h - 8, active ? COLOR_SELECT : COLOR_CODE_BG, 6);
        char num[] = { (char)('1' + i), 0 };
        ui_text(layer, COLOR_ACCENT, cx + 12, ty, num);
        const char *word = s->cand[first + i];
        size_t n = strlen(word), len = 0;
        int w = 0;
        while (len < n) {
            unsigned cp;
            int used = utf8_decode(word + len, n - len, &cp);
            w += glyph_w(F_UI, cp);
            if (w > width - 56) break;
            len += (size_t)used;
        }
        text_out(layer, F_UI, COLOR_HEAD, cx + 36, ty, word, len, false);
        if (len < n) ui_text(layer, COLOR_DIM, cx + width - 22, ty, "...");
    }
    x += count * width;
    char num[24];
    snprintf(num, sizeof num, "%d/%d", s->sel + 1, s->count);
    ui_text(layer, COLOR_TEXT, x + 66, ty, num);
    for (int i = 0; i < 2; i++) {
        int cx = x + 162 * i;
        candidate_rect[count + i] = (lv_area_t){cx, y, cx + 59, y + h - 1};
        fill(layer, cx + 3, y + 4, 54, h - 8, COLOR_BUTTON, 6);
        ui_text(layer, COLOR_HEAD, cx + 21, ty, i ? ">" : "<");
    }
}

/* 下の入力欄（検索、名前を付けて保存）と、確認 */
static void draw_bar(lv_layer_t *layer, int ox, int oy)
{
    int y = oy + SCREEN_H - BAR_H;
    int font_h = lv_font_get_line_height(E.font[F_UI]);
    int ty = y + (BAR_H - font_h) / 2;
    fill(layer, ox, y, VIEW_W, BAR_H, COLOR_PANEL, 0);
    fill(layer, ox, y, VIEW_W, 2, COLOR_ACCENT, 0);
    int x = ox + PAD_X;
    if (E.mode == MODE_CONFIRM) {
        ui_text(layer, COLOR_TEXT, x, ty, E.prompt);
        return;
    }
    const char *label = E.prompt_kind == PROMPT_FIND ? "Find: " : "Save as: ";
    const char *hint = E.prompt_kind == PROMPT_FIND ? "Enter: next    Esc: close" : "Enter: save    Esc: cancel";
    x += ui_text(layer, COLOR_ACCENT, x, ty, label);
    x += ui_text(layer, COLOR_HEAD, x, ty, E.prompt);
    if (bar_comp_len) {
        text_out(layer, F_UI, COLOR_HEAD, x, ty, bar_comp, bar_comp_len, false);
        int w = layout_text_width(F_UI, bar_comp, bar_comp_len);
        fill(layer, x, ty + font_h, w, 1, COLOR_TEXT, 0);
        if (bar_focus_len) {
            int fx = x + layout_text_width(F_UI, bar_comp, bar_focus_at);
            fill(layer, fx, ty + font_h - 1, layout_text_width(F_UI, bar_comp + bar_focus_at, bar_focus_len), 3,
                 COLOR_ACCENT, 0);
        }
        x += w;
    }
    if (E.blink_on && E.ime != IME_CONV)
        fill(layer, x + 1, ty, 2, font_h, COLOR_ACCENT, 0);
    int hint_w = layout_text_width(F_UI, hint, strlen(hint));
    ui_text(layer, COLOR_DIM, ox + VIEW_W - PAD_X - hint_w, ty, hint);
    if (E.ime == IME_CONV && E.cand_shown)
        draw_candidates(layer, SCREEN_H, y, ox);
}

static int files_top(void)
{
    int rows = (SCREEN_H - 64) / ROW_H;
    int top = E.file_sel - rows / 2;
    if (top > E.file_count - rows)
        top = E.file_count - rows;
    if (top < 0)
        top = 0;
    return top;
}

static void draw_files(lv_layer_t *layer, int ox, int oy)
{
    fill(layer, ox, oy, VIEW_W, SCREEN_H, COLOR_BG, 0);
    int x = ox + PAD_X;
    int w = ui_text(layer, COLOR_ACCENT, x, oy + 18, "Open");
    ui_text(layer, COLOR_DIM, x + w + 24, oy + 18, E.docs_dir);
    const char *hint = "Up / Down    Enter: open    Esc: cancel";
    ui_text(layer, COLOR_DIM, ox + VIEW_W - PAD_X - layout_text_width(F_UI, hint, strlen(hint)), oy + 18, hint);
    if (E.file_count == 0) {
        ui_text(layer, COLOR_TEXT, x, oy + 64 + 10, "No documents (.md, .txt) in this folder yet.");
        return;
    }
    int rows = (SCREEN_H - 64) / ROW_H;
    int top = files_top();
    for (int i = top; i < E.file_count && i < top + rows; i++) {
        int y = oy + 64 + (i - top) * ROW_H;
        if (i == E.file_sel)
            fill(layer, x - 12, y, VIEW_W - 2 * PAD_X + 24, ROW_H - 4, COLOR_SELECT, 6);
        ui_text(layer, i == E.file_sel ? COLOR_HEAD : COLOR_TEXT, x, y + 9, E.files[i].name);
        char size[40];
        if (E.files[i].size < 1024)
            snprintf(size, sizeof size, "%lld B", E.files[i].size);
        else
            snprintf(size, sizeof size, "%lld KB", (E.files[i].size + 512) / 1024);
        ui_text(layer, COLOR_DIM, ox + VIEW_W - PAD_X - layout_text_width(F_UI, size, strlen(size)), y + 9, size);
    }
}

static void cursor_rect(int *x, int *y, int *h)
{
    int line = layout_line_of(layout_cursor_disp(), E.bias_left);
    const vline_t *v = &E.lines[line];
    int font_h = lv_font_get_line_height(E.font[v->font]);
    *x = layout_x_of(line, layout_cursor_disp());
    *y = PAD_Y + v->y - E.scroll_y + (v->h - E.line_h[v->font]) + (E.line_h[v->font] - font_h) / 2;
    *h = font_h;
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(E.canvas, &a);
    int ox = a.x1;
    int oy = a.y1;

    if (E.mode == MODE_OPEN) {
        draw_files(layer, ox, oy);
        return;
    }
    if (E.line_count == 0)
        return;
    int view_bottom = E.scroll_y + SCREEN_H;
    for (int i = layout_line_at_y(E.scroll_y - PAD_Y > 0 ? E.scroll_y - PAD_Y : 0); i < E.line_count; i++) {
        const vline_t *v = &E.lines[i];
        if (v->y > view_bottom)
            break;
        draw_line(layer, i, ox, oy + PAD_Y + v->y - E.scroll_y);
    }

    if (E.preview) return;
    if (E.mode == MODE_EDIT) {
        if (E.blink_on && E.ime != IME_CONV) {
            int cx, cy, ch;
            cursor_rect(&cx, &cy, &ch);
            fill(layer, ox + cx, oy + cy, 2, ch, COLOR_ACCENT, 0);
        }
        if (E.ime == IME_CONV && E.cand_shown) {
            int line = layout_line_of(E.focus_at, false);
            const vline_t *v = &E.lines[line];
            int top = oy + PAD_Y + v->y - E.scroll_y;
            draw_candidates(layer, top + v->h, top, ox);
        }
    } else {
        draw_bar(layer, ox, oy);
    }
}

/* ---- カーソルの点滅 ---- */

static void blink_cb(lv_timer_t *t)
{
    (void)t;
    if (E.preview) return;
    E.blink_on = !E.blink_on;
    if (E.mode == MODE_EDIT && E.line_count > 0) {
        int cx, cy, ch;
        cursor_rect(&cx, &cy, &ch);
        lv_area_t a;
        lv_obj_get_coords(E.canvas, &a);
        lv_area_t r = { a.x1 + cx - 1, a.y1 + cy - 1, a.x1 + cx + 3, a.y1 + cy + ch + 1 };
        lv_obj_invalidate_area(E.canvas, &r);
    } else if (E.mode == MODE_PROMPT) {
        lv_obj_invalidate(E.canvas);
    }
}

/* ---- タッチ：叩いてカーソルを置く、なぞって送る ---- */

static int touch_moved;
static bool touch_scrolling;

static void touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev)
        return;
    if (code == LV_EVENT_PRESSED) {
        touch_moved = 0;
        touch_scrolling = false;
    } else if (code == LV_EVENT_PRESSING) {
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        touch_moved += v.y < 0 ? -v.y : v.y;
        if (touch_moved > TAP_SLOP)
            touch_scrolling = true;
        if (touch_scrolling && E.mode == MODE_EDIT && v.y != 0)
            layout_scroll_by(-v.y);
    } else if (code == LV_EVENT_RELEASED && !touch_scrolling) {
        lv_point_t p;
        lv_area_t a;
        lv_indev_get_point(indev, &p);
        lv_obj_get_coords(E.canvas, &a);
        int x = p.x - a.x1;
        int y = p.y - a.y1;
        if (E.ime == IME_CONV && E.cand_shown && candidate_count) {
            for (int i = 0; i < candidate_count + 2; i++) {
                lv_area_t r = candidate_rect[i];
                if (p.x >= r.x1 && p.x <= r.x2 && p.y >= r.y1 && p.y <= r.y2) {
                    editor_key(i < candidate_count ? '1' + i : i == candidate_count ? KEYS_PGUP : KEYS_PGDN);
                    return;
                }
            }
        }
        if (E.mode == MODE_OPEN) {
            int row = (y - 64) / ROW_H;
            if (y >= 64 && row + files_top() < E.file_count)
                editor_tap_file(row + files_top());
        } else if (E.mode == MODE_EDIT && E.line_count > 0) {
            int doc_y = y - PAD_Y + E.scroll_y;
            int line = layout_line_at_y(doc_y < 0 ? 0 : doc_y);
            const vline_t *v = &E.lines[line];
            if (E.preview && v->first && v->kind == MD_BULLET && doc_y >= v->y && doc_y < v->y + v->h) {
                size_t task = md_task(E.disp + v->start, v->end - v->start);
                int mx = layout_x_of(line, v->start + v->marker_len - 2);
                if (task && x >= mx - 14 && x < mx + 36) {
                    editor_toggle_task(v->start + task);
                    return;
                }
            }
            if (E.preview) {
                editor_tap_text(v->start, false);
                layout_show_cursor();
                return;
            }
            size_t pos = layout_pos_at(line, x);
            bool at_wrap = pos == E.lines[line].end && line + 1 < E.line_count && !E.lines[line + 1].first;
            editor_tap_text(layout_disp_to_doc(pos), at_wrap);
        }
    }
}

void layout_init(lv_obj_t *parent, const char *font_path, int body_px)
{
    load_fonts(font_path, body_px);
    E.canvas = lv_obj_create(parent);
    lv_obj_remove_style_all(E.canvas);
    lv_obj_set_pos(E.canvas, SIDE_W, 0);
    lv_obj_set_size(E.canvas, VIEW_W, SCREEN_H);
    lv_obj_set_clickable(E.canvas, true);
    lv_obj_set_scrollable(E.canvas, false);
    lv_obj_add_event_cb(E.canvas, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(E.canvas, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(E.canvas, touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(E.canvas, touch_cb, LV_EVENT_RELEASED, NULL);
    E.blink_on = true;
    lv_timer_create(blink_cb, 530, NULL);
}
