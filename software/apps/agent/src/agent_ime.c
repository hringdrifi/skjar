/* 未確定の文字は入力欄に混ぜない。確定した時だけカーソル位置に挿入する。 */
#include "agent_ime.h"
#include "keys_source.h"
#include "settings.h"
#include "../../write/src/kkc.h"
#include "../../write/src/files.h"
#include "../../write/src/romaji.h"
#include <stdio.h>
#include <string.h>

#define PAGE 9
#define ACCENT lv_color_hex(0xffab42)
#define PANEL lv_color_hex(0x23262c)
#define SELECTED lv_color_hex(0x305987)

static struct {
    kkc_t k;
    romaji_t roma;
    dict_t *dict;
    char kana[KKC_READING_MAX], history[768];
    bool loaded, enabled, paused, learn;
    lv_obj_t *input, *toggle, *send, *panel, *reading, *info, *choices[PAGE], *page[2], *nav[4];
} ime;

static void load_engine(void)
{
    if (ime.loaded)
        return;
    ime.loaded = true;
    kkc_init(&ime.k, NULL);
    if (kkc_open_anthy_profile(&ime.k, "skjar-agent"))
        return;
    const char *dir = settings_dir();
    if (dir && *dir) {
        char file[768];
        snprintf(file, sizeof file, "%s%sSKK-JISYO.L", dir, file_sep());
        ime.dict = dict_load(file);
        if (ime.learn) {
            snprintf(ime.history, sizeof ime.history, "%s%sagent-learn.txt", dir, file_sep());
            kkc_learn_load(&ime.k, ime.history);
        }
    }
#ifndef _WIN32
    if (!ime.dict)
        ime.dict = dict_load("/usr/share/skk/SKK-JISYO.L");
#endif
    ime.k.dict = ime.dict;
}

bool agent_ime_composing(void)
{
    return ime.kana[0] || ime.roma.pending[0];
}

static void refresh(void)
{
    bool active = agent_ime_composing();
    bool converting = ime.k.nseg > 0;
    lv_obj_set_pos(ime.info, converting ? 830 : 14, converting ? 18 : 74);
    lv_label_set_text(lv_obj_get_child(ime.toggle, 0), ime.enabled ? "JP" : "ABC");
    lv_obj_set_style_bg_color(ime.toggle, ime.enabled ? SELECTED : PANEL, 0);
    lv_label_set_text(lv_obj_get_child(ime.send, 0), active ? "Commit" : "Send");
    lv_obj_set_hidden(ime.panel, !active || ime.paused);
    if (!active || ime.paused)
        return;
    const char *engine = ime.k.anthy ? "Anthy" : ime.dict ? "SKK" : "Kana";
    for (int i = 0; i < 4; i++)
        lv_obj_set_hidden(ime.nav[i], !converting);
    for (int i = 0; i < 2; i++)
        lv_obj_set_hidden(ime.page[i], !converting);
    for (int i = 0; i < PAGE; i++)
        lv_obj_set_hidden(ime.choices[i], true);
    if (!converting) {
        lv_label_set_text_fmt(ime.reading, "%s%s", ime.kana, ime.roma.pending);
        lv_label_set_text_fmt(ime.info, "%s     Space  convert       Enter  commit       Ctrl+K  katakana       Esc  cancel", engine);
        return;
    }

    kkc_seg_t *seg = &ime.k.seg[ime.k.focus];
    char line[4096];
    size_t used = 0;
    for (int i = 0; i < ime.k.nseg; i++) {
        const kkc_seg_t *s = &ime.k.seg[i];
        bool focus = i == ime.k.focus;
        int n = snprintf(line + used, sizeof line - used, "%s%s%s ", focus ? "[ " : "",
                         s->cand[s->sel], focus ? " ]" : "");
        if (n < 0 || (size_t)n >= sizeof line - used) {
            line[used] = 0;
            break;
        }
        used += (size_t)n;
    }
    lv_label_set_text(ime.reading, line);
    lv_label_set_text_fmt(ime.info, "%s    %d / %d     %d / %d", engine, ime.k.focus + 1, ime.k.nseg,
                          seg->sel + 1, seg->count);
    int first = seg->sel / PAGE * PAGE;
    for (int i = 0; i < PAGE && first + i < seg->count; i++) {
        lv_obj_t *btn = ime.choices[i];
        lv_obj_set_hidden(btn, false);
        lv_obj_set_style_bg_color(btn, first + i == seg->sel ? SELECTED : PANEL, 0);
        lv_label_set_text_fmt(lv_obj_get_child(btn, 0), "%d  %s", i + 1, seg->cand[first + i]);
    }
}

void agent_ime_pause(bool paused)
{
    ime.paused = paused;
    refresh();
}

void agent_ime_cancel(void)
{
    ime.kana[0] = 0;
    romaji_reset(&ime.roma);
    kkc_clear(&ime.k);
    refresh();
}

static void flush_romaji(void)
{
    char tail[32];
    romaji_flush(&ime.roma, tail, sizeof tail);
    strcat(ime.kana, tail);
}

static void commit(bool katakana)
{
    if (!agent_ime_composing())
        return;
    static char out[KKC_MAX_SEG * 1024];
    flush_romaji();
    if (katakana)
        kana_to_katakana(ime.kana, strlen(ime.kana), out, sizeof out);
    else if (ime.k.nseg) {
        kkc_result(&ime.k, out, sizeof out);
        if (ime.learn)
            kkc_commit(&ime.k);
    } else
        strcpy(out, ime.kana);
    lv_textarea_add_text(ime.input, out);
    agent_ime_cancel();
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

bool agent_ime_key(uint32_t key)
{
    if (ime.paused)
        return true;
    unsigned k = KEYS_KEY(key);
    if (key & KEYS_CTRL) {
        if (k == ' ' || k == 'j') {
            commit(false);
            load_engine();
            ime.enabled = !ime.enabled;
        } else if (k == 'k' && ime.enabled)
            commit(true);
        refresh();
        return true;
    }
    if (!ime.enabled)
        return false;
    if (ime.k.nseg) {
        switch (k) {
        case KEYS_ENTER: commit(false); break;
        case KEYS_BACKSPACE:
        case KEYS_ESC: kkc_clear(&ime.k); break;
        case KEYS_UP: kkc_select(&ime.k, -1); break;
        case ' ':
        case KEYS_DOWN: kkc_select(&ime.k, 1); break;
        case KEYS_PGUP:
        case KEYS_PGDN: {
            kkc_seg_t *s = &ime.k.seg[ime.k.focus];
            int next = s->sel + (k == KEYS_PGUP ? -PAGE : PAGE);
            kkc_pick(&ime.k, next < 0 ? 0 : next >= s->count ? s->count - 1 : next);
            break;
        }
        case KEYS_TAB: kkc_focus(&ime.k, key & KEYS_SHIFT ? -1 : 1); break;
        case KEYS_LEFT:
        case KEYS_RIGHT:
            if (key & KEYS_SHIFT)
                kkc_resize(&ime.k, k == KEYS_LEFT ? -1 : 1);
            else
                kkc_focus(&ime.k, k == KEYS_LEFT ? -1 : 1);
            break;
        default:
            if (k >= '1' && k <= '9')
                choose(k - '1');
            else if (k >= 32 && k < 127) {
                commit(false);
                return agent_ime_key(key);
            }
        }
    } else if (agent_ime_composing() && (k == ' ' || k == KEYS_DOWN)) {
        flush_romaji();
        kkc_convert(&ime.k, ime.kana);
    } else if (k > 32 && k < 127) {
        /* pending の残りと今回の出力を合わせても 32 バイト以内。 */
        if (strlen(ime.kana) + 64 >= sizeof ime.kana)
            commit(false);
        char out[32];
        romaji_feed(&ime.roma, (char)k, out, sizeof out);
        strcat(ime.kana, out);
    } else if (!agent_ime_composing()) {
        return false;
    } else if (k == KEYS_ENTER) {
        commit(false);
    } else if (k == KEYS_ESC) {
        agent_ime_cancel();
    } else if (k == KEYS_BACKSPACE && !romaji_backspace(&ime.roma)) {
        size_t n = strlen(ime.kana);
        while (n && ((unsigned char)ime.kana[--n] & 0xc0) == 0x80) {}
        ime.kana[n] = 0;
    }
    refresh();
    return true;
}

static void pressed(lv_event_t *e)
{
    agent_ime_key((uint32_t)(uintptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, const char *s, const lv_font_t *font, uint32_t key)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, 48);
    lv_obj_set_style_pad_all(b, 4, 0);
    lv_obj_set_style_bg_color(b, PANEL, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_radius(b, 7, 0);
    lv_obj_add_event_cb(b, pressed, LV_EVENT_CLICKED, (void *)(uintptr_t)key);
    lv_obj_t *label = lv_label_create(b);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_size(label, w - 10, lv_font_get_line_height(font));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_SCROLL);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(label, s);
    lv_obj_center(label);
    return b;
}

void agent_ime_create(lv_obj_t *chat, lv_obj_t *bar, lv_obj_t *field, lv_obj_t *send,
                      const lv_font_t *font, int left, int width, int bottom, bool learn)
{
    ime.input = field;
    ime.send = send;
    ime.learn = learn;
    ime.toggle = button(bar, 0, 0, 96, "ABC", &lv_font_montserrat_20, KEYS_CTRL | ' ');
    lv_obj_move_to_index(ime.toggle, 0);
    ime.panel = lv_obj_create(chat);
    lv_obj_remove_style_all(ime.panel);
    lv_obj_set_pos(ime.panel, left, bottom - 118);
    lv_obj_set_size(ime.panel, width, 118);
    lv_obj_set_scrollable(ime.panel, false);
    lv_obj_set_style_bg_color(ime.panel, lv_color_hex(0x101317), 0);
    lv_obj_set_style_bg_opa(ime.panel, LV_OPA_COVER, 0);
    ime.reading = lv_label_create(ime.panel);
    lv_obj_set_pos(ime.reading, 14, 12);
    lv_obj_set_width(ime.reading, width - 790);
    lv_obj_set_style_text_font(ime.reading, font, 0);
    lv_obj_set_style_text_color(ime.reading, ACCENT, 0);
    lv_label_set_long_mode(ime.reading, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    ime.info = lv_label_create(ime.panel);
    lv_obj_set_style_text_font(ime.info, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ime.info, lv_color_white(), 0);
    const char *labels[] = {"Prev", "Next", "Shorter", "Longer"};
    const uint32_t keys[] = {KEYS_LEFT, KEYS_RIGHT, KEYS_SHIFT | KEYS_LEFT, KEYS_SHIFT | KEYS_RIGHT};
    for (int i = 0; i < 4; i++)
        ime.nav[i] = button(ime.panel, width - 500 + i * 124, 6, 118, labels[i], &lv_font_montserrat_20, keys[i]);
    for (int i = 0; i < PAGE; i++)
        ime.choices[i] = button(ime.panel, 8 + i * 161, 62, 155, "", font, '1' + i);
    ime.page[0] = button(ime.panel, width - 132, 62, 58, "<", &lv_font_montserrat_20, KEYS_PGUP);
    ime.page[1] = button(ime.panel, width - 68, 62, 58, ">", &lv_font_montserrat_20, KEYS_PGDN);
    lv_obj_set_hidden(ime.panel, true);
}

void agent_ime_close(void)
{
    if (ime.history[0] && ime.k.learn_dirty && file_make_dirs(settings_dir()))
        kkc_learn_save(&ime.k, ime.history);
    kkc_free(&ime.k);
    dict_free(ime.dict);
    memset(&ime, 0, sizeof ime);
}
