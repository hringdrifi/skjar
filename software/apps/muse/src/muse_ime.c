/* 変換の前の字も入力欄の中に出す。候補の列は、欄のすぐ上に出す。変換の中身は Write と同じ（skjar-ime）。 */
#include "muse_ime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../write/src/files.h"
#include "../../write/src/kkc.h"
#include "../../write/src/romaji.h"
#include "keys_source.h"
#include "settings.h"

#define PAGE            9
#define CHOICES_W       1400
#define COLOR_BACK      lv_color_hex(0x1C2B33)
#define COLOR_BUTTON    lv_color_hex(0x2C3E48)
#define COLOR_SELECTED  lv_color_hex(0x0064E0)
#define COLOR_TEXT      lv_color_hex(0xF1F4F7)

static struct {
    kkc_t k;
    romaji_t roma;
    dict_t *dict;
    char kana[KKC_READING_MAX], history[768], hint[160];
    bool loaded, enabled;
    int shown;                  /* 入力欄に入れてある、確定していない字の数 */
    lv_obj_t *input, *toggle, *strip, *choices[PAGE], *page[2];
    void (*changed)(void);
} ime;

static void load_engine(void)
{
    if (ime.loaded)
        return;
    ime.loaded = true;
    kkc_init(&ime.k, NULL);
    if (kkc_open_anthy_profile(&ime.k, "skjar-muse"))
        return;
    const char *dir = settings_dir();
    if (dir && *dir) {
        char file[768];
        snprintf(file, sizeof file, "%s%sSKK-JISYO.L", dir, file_sep());
        ime.dict = dict_load(file);
        snprintf(ime.history, sizeof ime.history, "%s%smuse-learn.txt", dir, file_sep());
        kkc_learn_load(&ime.k, ime.history);
    }
#ifndef _WIN32
    if (!ime.dict)
        ime.dict = dict_load("/usr/share/skk/SKK-JISYO.L");
#endif
    ime.k.dict = ime.dict;
}

bool muse_ime_composing(void)
{
    return ime.kana[0] || ime.roma.pending[0];
}

const char *muse_ime_hint(void)
{
    return muse_ime_composing() ? ime.hint : NULL;
}

static int chars(const char *s)
{
    int n = 0;
    for (; *s; s++)
        n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

static size_t bytes(const char *s, uint32_t count)
{
    const char *p = s;
    for (; *p && count; count--)
        do
            p++;
        while (((unsigned char)*p & 0xC0) == 0x80);
    return (size_t)(p - s);
}

/* 入力欄の、確定していない字を入れ替える。from から count 字に色を敷く。
 * 1 字ずつ消して足すと、そのたびに組み直しになって遅いので、欄の文ごと入れ替える */
static void show_in_field(const char *text, int from, int count)
{
    const char *old = lv_textarea_get_text(ime.input);
    uint32_t start = lv_textarea_get_cursor_pos(ime.input) - (uint32_t)ime.shown;
    size_t head = bytes(old, start), cut = bytes(old + head, (uint32_t)ime.shown);
    size_t len = strlen(text), tail = strlen(old + head + cut);
    if (cut || len) {
        char *line = malloc(head + len + tail + 1);
        if (!line)
            return;
        memcpy(line, old, head);
        memcpy(line + head, text, len);
        memcpy(line + head + len, old + head + cut, tail + 1);
        lv_textarea_set_text(ime.input, line);
        free(line);
        ime.shown = chars(text);
        lv_textarea_set_cursor_pos(ime.input, (int32_t)start + ime.shown);
    }
    lv_obj_t *label = lv_textarea_get_label(ime.input);
    start += (uint32_t)from;
    lv_label_set_text_selection_start(label, count ? start : LV_LABEL_TEXT_SELECTION_OFF);
    lv_label_set_text_selection_end(label, count ? start + (uint32_t)count : LV_LABEL_TEXT_SELECTION_OFF);
}

static void refresh(void)
{
    static char line[KKC_MAX_SEG * 1024];
    bool converting = ime.k.nseg > 0;
    lv_label_set_text(lv_obj_get_child(ime.toggle, 0), ime.enabled ? "あ" : "A");
    lv_obj_set_style_bg_color(ime.toggle, ime.enabled ? COLOR_SELECTED : COLOR_BUTTON, 0);
    lv_obj_set_hidden(ime.strip, !converting);
    if (!converting) {
        snprintf(line, sizeof line, "%s%s", ime.kana, ime.roma.pending);
        show_in_field(line, 0, chars(line));
        snprintf(ime.hint, sizeof ime.hint, "Space 変換   Enter 確定   Ctrl+K カタカナ");
    } else {
        const kkc_seg_t *seg = &ime.k.seg[ime.k.focus];
        size_t used = 0;
        int from = 0;
        line[0] = '\0';
        for (int i = 0; i < ime.k.nseg; i++) {
            const char *word = ime.k.seg[i].cand[ime.k.seg[i].sel];
            size_t len = strlen(word);
            if (used + len >= sizeof line)
                break;
            memcpy(line + used, word, len + 1);
            used += len;
            if (i < ime.k.focus)
                from += chars(word);
        }
        show_in_field(line, from, chars(seg->cand[seg->sel]));
        int first = seg->sel / PAGE * PAGE;
        for (int i = 0; i < PAGE; i++) {
            bool used_here = first + i < seg->count;
            lv_obj_set_hidden(ime.choices[i], !used_here);
            if (!used_here)
                continue;
            lv_obj_set_style_bg_color(ime.choices[i], first + i == seg->sel ? COLOR_SELECTED : COLOR_BUTTON, 0);
            lv_label_set_text_fmt(lv_obj_get_child(ime.choices[i], 0), "%d %s", i + 1, seg->cand[first + i]);
        }
        for (int i = 0; i < 2; i++)
            lv_obj_set_hidden(ime.page[i], seg->count <= PAGE);
        snprintf(ime.hint, sizeof ime.hint, "%d / %d   Space 次の候補   Tab 次の文節   Enter 確定",
                 seg->sel + 1, seg->count);
    }
    ime.changed();
}

static void clear(void)
{
    ime.kana[0] = '\0';
    romaji_reset(&ime.roma);
    kkc_clear(&ime.k);
}

static void flush_romaji(void)
{
    char tail[32];
    romaji_flush(&ime.roma, tail, sizeof tail);
    strcat(ime.kana, tail);     /* 残りの分は、足すたびに空けてある（muse_ime_key） */
}

static void commit(bool katakana)
{
    if (!muse_ime_composing())
        return;
    static char out[KKC_MAX_SEG * 1024];
    flush_romaji();
    if (katakana) {
        kana_to_katakana(ime.kana, strlen(ime.kana), out, sizeof out);
    } else if (ime.k.nseg) {
        kkc_result(&ime.k, out, sizeof out);
        kkc_commit(&ime.k);
    } else {
        snprintf(out, sizeof out, "%s", ime.kana);
    }
    show_in_field("", 0, 0);
    lv_textarea_add_text(ime.input, out);
    clear();
}

static void choose(int n)
{
    kkc_seg_t *s = &ime.k.seg[ime.k.focus];
    int index = s->sel / PAGE * PAGE + n;
    if (index >= s->count)
        return;
    kkc_pick(&ime.k, index);
    if (ime.k.focus + 1 == ime.k.nseg)
        commit(false);
    else
        kkc_focus(&ime.k, 1);
}

/* 候補を選んでいるときのキー。false なら、確定したので改めて打ち直す */
static bool converting_key(uint32_t key, uint32_t k)
{
    if (k == KEYS_ENTER) {
        commit(false);
    } else if (k == KEYS_ESC || k == KEYS_BACKSPACE || k == '`') {
        kkc_clear(&ime.k);
    } else if (k == ' ' || k == KEYS_DOWN) {
        kkc_select(&ime.k, (key & KEYS_SHIFT) ? -1 : 1);
    } else if (k == KEYS_UP) {
        kkc_select(&ime.k, -1);
    } else if (k == KEYS_PGUP || k == KEYS_PGDN) {
        const kkc_seg_t *s = &ime.k.seg[ime.k.focus];
        kkc_pick(&ime.k, LV_CLAMP(0, s->sel + (k == KEYS_PGUP ? -PAGE : PAGE), s->count - 1));
    } else if (k == KEYS_TAB) {
        kkc_focus(&ime.k, (key & KEYS_SHIFT) ? -1 : 1);
    } else if (k == KEYS_LEFT || k == KEYS_RIGHT) {
        int d = k == KEYS_LEFT ? -1 : 1;
        if (key & KEYS_SHIFT)
            kkc_resize(&ime.k, d);
        else
            kkc_focus(&ime.k, d);
    } else if (k >= '1' && k <= '9') {
        choose((int)k - '1');
    } else if (k > 0x20 && k < 0x7F) {
        commit(false);
        return false;
    }
    return true;
}

bool muse_ime_key(uint32_t key)
{
    uint32_t k = KEYS_KEY(key);
    if (key & KEYS_CTRL) {
        if (k == ' ' || k == 'j') {
            commit(false);
            load_engine();
            ime.enabled = !ime.enabled;
        } else if (k == 'k' && muse_ime_composing()) {
            commit(true);
        } else {
            return muse_ime_composing();
        }
        refresh();
        return true;
    }
    if (!ime.enabled)
        return false;
    if (ime.k.nseg && converting_key(key, k)) {
        refresh();
        return true;
    }
    bool composing = muse_ime_composing();
    if (!composing && (k <= 0x20 || k >= 0x7F))
        return false;
    if (k == ' ' || k == KEYS_DOWN) {
        flush_romaji();
        kkc_convert(&ime.k, ime.kana);
    } else if (k > 0x20 && k < 0x7F) {
        /* ローマ字の残りと今回の分を合わせても 32 バイトに収まる */
        if (strlen(ime.kana) + 64 >= sizeof ime.kana)
            commit(false);
        char out[32];
        romaji_feed(&ime.roma, (char)k, out, sizeof out);
        strcat(ime.kana, out);
    } else if (k == KEYS_ENTER) {
        commit(false);
    } else if (k == KEYS_ESC) {
        clear();
    } else if (k == KEYS_BACKSPACE && !romaji_backspace(&ime.roma)) {
        size_t n = strlen(ime.kana);
        while (n && ((unsigned char)ime.kana[--n] & 0xC0) == 0x80) {}
        ime.kana[n] = '\0';
    }
    refresh();
    return true;
}

static void pressed(lv_event_t *e)
{
    muse_ime_key((uint32_t)(uintptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t key)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_scrollable(b, false);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 48);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_style_radius(b, 24, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, COLOR_BUTTON, 0);
    lv_obj_add_event_cb(b, pressed, LV_EVENT_CLICKED, (void *)(uintptr_t)key);
    lv_obj_t *label = lv_label_create(b);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, COLOR_TEXT, 0);
    lv_label_set_text(label, text);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
    return b;
}

static lv_obj_t *row(lv_obj_t *parent, int w, lv_flex_align_t align)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_scrollable(r, false);
    lv_obj_set_size(r, w, LV_PCT(100));
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, align, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    return r;
}

void muse_ime_create(lv_obj_t *screen, lv_obj_t *input, const lv_font_t *font, int x, int foot_y, int width,
                     void (*changed)(void))
{
    ime.input = input;
    ime.changed = changed;
    lv_obj_t *label = lv_textarea_get_label(input);
    lv_obj_set_style_bg_color(label, COLOR_SELECTED, LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(label, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_text_color(label, COLOR_TEXT, LV_PART_SELECTED);

    ime.toggle = button(screen, "A", font, KEYS_CTRL | ' ');
    lv_obj_set_pos(ime.toggle, x, foot_y + 7);
    lv_obj_set_width(ime.toggle, 60);
    lv_obj_set_style_pad_hor(ime.toggle, 0, 0);
    lv_obj_center(lv_obj_get_child(ime.toggle, 0));
    lv_obj_set_ext_click_area(ime.toggle, 8);

    ime.strip = lv_obj_create(screen);
    lv_obj_remove_style_all(ime.strip);
    lv_obj_set_scrollable(ime.strip, false);
    lv_obj_set_pos(ime.strip, x, foot_y - 64);
    lv_obj_set_size(ime.strip, width, 60);
    lv_obj_set_style_bg_opa(ime.strip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(ime.strip, COLOR_BACK, 0);
    lv_obj_t *left = row(ime.strip, CHOICES_W, LV_FLEX_ALIGN_START);
    for (int i = 0; i < PAGE; i++)
        ime.choices[i] = button(left, "", font, (uint32_t)('1' + i));
    lv_obj_t *right = row(ime.strip, width - CHOICES_W, LV_FLEX_ALIGN_END);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);
    ime.page[0] = button(right, "<", font, KEYS_PGUP);
    ime.page[1] = button(right, ">", font, KEYS_PGDN);
    button(right, "縮める", font, KEYS_SHIFT | KEYS_LEFT);
    button(right, "伸ばす", font, KEYS_SHIFT | KEYS_RIGHT);
    lv_obj_set_hidden(ime.strip, true);
}

void muse_ime_close(void)
{
    if (ime.history[0] && ime.k.learn_dirty && file_make_dirs(settings_dir()))
        kkc_learn_save(&ime.k, ime.history);
    if (ime.loaded)
        kkc_free(&ime.k);
    dict_free(ime.dict);
    memset(&ime, 0, sizeof ime);
}
