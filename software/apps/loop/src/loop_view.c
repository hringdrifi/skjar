/*
 * skjar-loop の画面。1920 × 480 の横長。
 *   上の帯：終わるボタン、題、再生、テンポ、スウィング、知らせ
 *   左：トラック 8 本（名前のボタンで選んで鳴らす、M でミュート）
 *   真ん中：16 ステップの格子（4 つずつまとめる）。上の細い印が再生の位置
 *   右：選んだトラックの音量と音色（VOLUME と、トラックの種類ごとのパラメーター）、サンプル（録る・読む）
 *   ? で、格子の上にキーの説明を出す
 *
 * キー（サイバーデッキモードの基本のレイヤーにある字だけを使う。; [ ] はスペースの長押しが要るので使わない。
 * 小文字は演奏、Shift ＋ 英字は操作）：
 *   q w e r t y u i ：ステップ 1〜8      a s d f g h j k ：ステップ 9〜16（選んだトラック）
 *   z x c v b n m , ：トラック 1〜8 を選んで鳴らす（↑ ↓ でも選べる。鳴らさない）
 *   Space：再生・停止     o p：テンポ −1 ＋1（O P で ±10。← → でも ±1）     l L：スウィング −1 ＋1
 *   Enter：右の欄の次の段（VOLUME → 音色 → VOLUME …）     . /：その段の値を −・＋（止まっていれば鳴らして聴かせる）
 *   M：ミュート     C：トラックのステップを消す
 *   R：マイクで録る・止める（サンプルのトラック）     J K：Recordings の前・次の .wav を読む
 *   ?：キーの説明を出す・消す     Esc：終わる（説明が出ていれば、説明を消す）
 *
 * 描き直すのは、変わったところだけ（CM0 はソフトウェアで描く）。再生中に毎回動くのは、再生の位置の印と、
 * 鳴ったトラックの名前の光だけ。
 */
#include "loop_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_out.h"
#include "loop_leds.h"
#include "pattern_edit.h"
#include "keys_source.h"
#include "mic.h"
#include "project.h"
#include "sample.h"
#include "midi_out.h"

#define SCREEN_W    1920
#define SCREEN_H    480

#define GRID_Y      84
#define ROW_PITCH   49
#define ROW_H       44
#define TRACK_X     16
#define TRACK_W     196
#define MUTE_X      218
#define MUTE_W      58
#define CELL_X      296
#define CELL_PITCH  82
#define CELL_GAP    8           /* 4 ステップごとの隙間 */
#define CELL_W      76
#define PANEL_X     1648
#define PANEL_W     256

#define REC_MAX_FRAMES  (ENGINE_RATE * 4)   /* 録るのは 4 秒まで */
#define FLASH_MS    90
#define STATUS_MS   3500
#define STATUS_HINT "Space to play. ? shows the keys"
#define SAVE_DELAY_MS 2000
#define SAMPLE_LIST_MAX 500

#define C_BG        0x111418
#define C_PANEL     0x1A1F26
#define C_CELL      0x262C35
#define C_CELL_BEAT 0x323A45        /* 4 つの組の頭 */
#define C_ON        0xF0A030        /* アンバー：鳴らすステップ（ここだけ色を付ける） */
#define C_ON_MUTED  0x6E5326
#define C_BUTTON    0x2A313B
#define C_SELECTED  0x3B4858
#define C_TEXT      0xE6EAEE
#define C_DIM       0x8B949E
#define C_FAINT     0x4A535E
#define C_RED       0xE5484D
#define C_PLAYHEAD  0xE6EAEE

/* ボタンが送るキー（文字のキーと重ならない値） */
#define KEY_PLAY    0x100
#define KEY_TEMPO_DN 0x101
#define KEY_TEMPO_UP 0x102
#define KEY_SWING_DN 0x103
#define KEY_SWING_UP 0x104
#define KEY_HELP    0x107
#define KEY_ROW_DN  0x200           /* + 段の番号：その段を選んで − */
#define KEY_ROW_UP  0x210           /* + 段の番号：その段を選んで ＋ */
#define KEY_ROW_SEL 0x220           /* + 段の番号：その段を選ぶ */

#define PANEL_ROWS  (1 + ENGINE_PARAMS)     /* VOLUME と音色 */
#define PROW_Y      52
#define PROW_PITCH  48
#define PROW_H      44

static engine_t *eng;
static loop_options_t opt;
static void (*quit_cb)(void);

static int sel;                                 /* 選んだトラック */
static project_paths_t paths;                   /* サンプルのファイル（サンプラーのトラック） */

static int page, cursor;
static bool note_mode;

#define KEY_MIX_CELL 0x500
#define MIX_ROWS (FX_COUNT + 1)
static const int mixer_params[MIX_ROWS] = {-1, FX_PAN, FX_LOW, FX_HIGH, FX_DRIVE, FX_DELAY, FX_ROOM};
static const char *const mix_names[MIX_ROWS] = {"VOLUME", "PAN", "LOW PASS", "HIGH PASS", "DRIVE", "DELAY", "REVERB"};
static const char hold_keys[] = LOOP_FX_KEYS;
static lv_obj_t *mixer, *mix_play, *mix_titles[ENGINE_TRACKS], *mix_labels[MIX_ROWS];
static lv_obj_t *mix_values[MIX_ROWS][ENGINE_TRACKS], *pads[FX_PAN], *mix_mute;
static int mix_row;
static unsigned touch_mask, held_mask;

static history_t histories[ENGINE_PATTERNS];
static pattern_clip_t clip;
static lv_obj_t *bank, *bank_lbl, *slots[ENGINE_PATTERNS], *detail, *detail_title;
static lv_obj_t *values[5], *detail_on, *paste_lbl;
static int last_current = -1, field;
static bool editing;
enum { BASIC, TIME_PAGE, LOCK_PAGE };
static int detail_page;
static lv_obj_t *tabs[3], *detail_rows[5], *detail_names[5], *detail_hint;
static lv_obj_t *tools, *scope_lbl, *range_values[3];
static int range_start, range_end, density = 35, range_field;
static bool all_tracks;
static uint32_t random_seed;

#define KEY_TAB         0x330
#define KEY_RESET_ROW   0x340
#define KEY_RANGE_DN    0x350
#define KEY_RANGE_UP    0x360
static const char pattern_keys[] = LOOP_STEP_KEYS;

#define KEY_DETAIL_DOWN 0x300
#define KEY_DETAIL_UP   0x310
#define KEY_ENABLE      0x320
#define KEY_PASTE_STEP  0x321

static pattern_t *pattern(void)
{
    return &eng->patterns[eng->selected];
}

static step_t *cell(void)
{
    return &pattern()->cells[sel][page * ENGINE_BAR + cursor];
}

static void remember(void)
{
    remember_pattern(&histories[eng->selected], pattern());
}

static lv_obj_t *page_lbl, *length_lbl, *note_lbl;
static lv_obj_t *note_labels[ENGINE_TRACKS][ENGINE_BAR];
static lv_obj_t *cells[ENGINE_TRACKS][ENGINE_BAR];
static lv_obj_t *track_btn[ENGINE_TRACKS], *track_lbl[ENGINE_TRACKS], *mute_btn[ENGINE_TRACKS];
static lv_obj_t *playhead;
static lv_obj_t *play_lbl, *tempo_lbl, *swing_lbl, *status_lbl;
static lv_obj_t *sel_lbl, *sample_lbl, *rec_btn, *rec_lbl, *load_prev_btn, *load_next_btn;
static lv_obj_t *prow[PANEL_ROWS], *prow_name[PANEL_ROWS], *prow_value[PANEL_ROWS];
static lv_obj_t *help_box;
static int sel_row;                             /* 右の欄で選んだ段（0 が VOLUME） */

static int shown_step = -2;
static uint32_t seen_triggers[ENGINE_TRACKS];
static uint32_t flash_left[ENGINE_TRACKS];
static uint32_t status_left;
static uint32_t save_left;
static bool dirty;

/* 録音 */
static bool recording, mix_record, split_record;
static lv_obj_t *wave_empty, *wave_ok, *wave_panel, *wave_plot, *wave_info, *wave_hint, *wave_choke, *wave_step;
static lv_obj_t *wave_in, *wave_out, *wave_pads[ENGINE_TRACKS], *wave_buttons[3], *wave_transport;
static int wave_slice, wave_confirm;
static bool edit_end;
static void refresh_wave(void);
static void rebuild_wave(void);
static float *rec_buf;
static int rec_frames;
static int rec_track;
static uint32_t rec_shown_ms = UINT32_MAX;

/* ---- 部品 ---- */

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int y, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, s);
    return l;
}

static void button_cb(lv_event_t *ev)
{
    loop_view_key((uint32_t)(uintptr_t)lv_event_get_user_data(ev));
}

/* key を送るボタン。中の字を返す */
static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, const lv_font_t *font, const char *s,
                        uint32_t key, lv_obj_t **btn_out)
{
    lv_obj_t *b = box(parent, x, y, w, h, C_BUTTON, 8);
    lv_obj_set_clickable(b, true);
    lv_obj_add_event_cb(b, button_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)key);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(C_TEXT), 0);
    lv_label_set_text(l, s);
    lv_obj_center(l);
    if (btn_out)
        *btn_out = b;
    return l;
}

/* ---- 見せる ---- */

static void note_name(int note, char *out, size_t size)
{
    static const char *const names[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    snprintf(out, size, "%s%d", names[note % 12], note / 12 - 1);
}

static void show_cell(int t, int s)
{
    const track_t *tr = &eng->tracks[t];
    uint32_t c;
    int index = page * ENGINE_BAR + s;
    const step_t *v = &pattern()->cells[t][index];
    bool on = v->on;
    char name[8] = "";
    if (on && !engine_is_drum(tr->sound))
        note_name(v->note, name, sizeof name);
    if (on && !engine_is_drum(tr->sound) && v->chord)
        strcat(name, v->chord == 1 ? "M" : v->chord == 2 ? "m" : "o");
    if (on && tr->sound == SAMPLER && v->slice)
        snprintf(name, sizeof name, "S%d", v->slice);
    if (on && v->every > 1)
        snprintf(name, sizeof name, "1/%d", v->every);
    else if (on && v->repeats > 1)
        snprintf(name, sizeof name, "x%d", v->repeats);
    else if (on && v->chance < 100)
        snprintf(name, sizeof name, "%d%%", v->chance);
    if (on && v->lock_mask && v->lock_sound == tr->sound && strlen(name) < sizeof name - 1)
        strcat(name, "*");
    lv_label_set_text(note_labels[t][s], name);
    lv_obj_set_style_border_width(cells[t][s], (note_mode || editing) && t == sel && s == cursor ? 3 : 0, 0);
    if (on)
        c = tr->mute ? C_ON_MUTED : C_ON;
    else
        c = (s % 4 == 0) ? C_CELL_BEAT : C_CELL;
    if (index >= track_length(pattern(), t))
        c = on ? C_ON_MUTED : C_PANEL;
    lv_obj_set_style_bg_color(cells[t][s], lv_color_hex(c), 0);
}

/* トラックの名前の色：鳴った直後はアンバー、ミュートか空のサンプルは薄く */
static void show_track_name(int t)
{
    const track_t *tr = &eng->tracks[t];
    bool empty = tr->sound == SAMPLER && !tr->sample.data;
    uint32_t color = flash_left[t] ? C_ON : (tr->mute || empty) ? C_FAINT : C_TEXT;
    lv_obj_set_style_text_color(track_lbl[t], lv_color_hex(color), 0);
}

static void show_track(int t)
{
    const track_t *tr = &eng->tracks[t];
    lv_obj_set_style_bg_color(track_btn[t], lv_color_hex(t == sel ? C_SELECTED : C_BUTTON), 0);
    char title[32];
    snprintf(title, sizeof title, "%d  %s", t + 1, engine_track_name(tr->sound));
    if (pattern()->lengths[t])
        snprintf(title, sizeof title, "%d %s /%d", t + 1,
                 tr->sound == MIDI_OUT ? "MIDI" : engine_track_name(tr->sound), track_length(pattern(), t));
    lv_label_set_text(track_lbl[t], title);
    show_track_name(t);
    lv_obj_set_style_bg_color(mute_btn[t], lv_color_hex(tr->mute ? C_RED : C_BUTTON), 0);
    for (int s = 0; s < ENGINE_BAR; s++)
        show_cell(t, s);
}

static void show_bank(void)
{
    char text[32];
    audio_lock();
    int current = eng->current;
    audio_unlock();
    last_current = current;
    if (eng->mode && eng->chain_len && eng->playing)
        snprintf(text, sizeof text, "PLAY %c", 'A' + current);
    else if (current == eng->selected)
        snprintf(text, sizeof text, "BANK %c", 'A' + current);
    else
        snprintf(text, sizeof text, "%c > %c", 'A' + current, 'A' + eng->selected);
    lv_label_set_text(bank_lbl, text);
    if (lv_obj_is_hidden(bank))
        return;
    for (int i = 0; i < ENGINE_PATTERNS; i++) {
        const pattern_t *p = &eng->patterns[i];
        bool used = false;
        for (int t = 0; t < ENGINE_TRACKS && !used; t++)
            for (int j = 0; j < ENGINE_STEPS && !used; j++)
                used = p->cells[t][j].on;
        snprintf(text, sizeof text, "%c   %s%d", 'A' + i, used ? "" : "- ", p->length);
        lv_label_set_text(slots[i], text);
        lv_obj_set_style_text_color(slots[i], lv_color_hex(i == eng->selected ? C_BG : used ? C_TEXT : C_DIM), 0);
        lv_obj_set_style_bg_color(lv_obj_get_parent(slots[i]),
                                   lv_color_hex(i == eng->selected ? C_ON : C_BUTTON), 0);
    }
    const char *names[] = {"EMPTY", "STEP", "BAR", "TRACK", "PATTERN"};
    snprintf(text, sizeof text, "PASTE   %s", names[clip.kind]);
    lv_label_set_text(paste_lbl, text);
}

static int detail_count(void)
{
    if (detail_page == LOCK_PAGE)
        return engine_param_count(eng->tracks[sel].sound);
    return detail_page == TIME_PAGE ? 3 : 5;
}

static void show_detail(void)
{
    lv_obj_set_hidden(detail, !editing);
    if (!editing)
        return;
    const step_t *v = cell();
    char buf[32];
    snprintf(buf, sizeof buf, "T%d   STEP %02d", sel + 1, page * ENGINE_BAR + cursor + 1);
    lv_label_set_text(detail_title, buf);
    lv_label_set_text(detail_on, v->on ? "ON" : "OFF");
    lv_obj_set_style_text_color(detail_on, lv_color_hex(v->on ? C_ON : C_DIM), 0);
    const track_t *tr = &eng->tracks[sel];
    static const char *const basic[] = {"NOTE", "VELOCITY", "GATE", "CHANCE", "REPEAT"};
    static const char *const rhythm[] = {"MICRO", "EVERY", "TRK LEN"};
    int count = detail_count();
    if (field >= count)
        field = 0;
    for (int i = 0; i < 3; i++)
        lv_obj_set_style_bg_color(lv_obj_get_parent(tabs[i]), lv_color_hex(i == detail_page ? C_SELECTED : C_BUTTON), 0);
    lv_obj_set_hidden(detail_hint, detail_page == BASIC);
    lv_label_set_text(detail_hint, detail_page == TIME_PAGE ?
        "MICRO  % of a step\nEVERY  track cycles\nTRK LEN  steps per cycle\nTap a value to reset" :
        "Tap value to lock / release");
    lv_obj_set_y(detail_hint, detail_page == TIME_PAGE ? 204 : 256);
    for (int i = 0; i < 5; i++) {
        lv_obj_set_hidden(detail_rows[i], i >= count);
        if (i >= count)
            continue;
        bool locked = false;
        const char *name = basic[i];
        if (detail_page == TIME_PAGE) {
            name = rhythm[i];
            if (i == 0)
                snprintf(buf, sizeof buf, "%+d%%", v->timing);
            else if (i == 1)
                snprintf(buf, sizeof buf, "%d", v->every ? v->every : 1);
            else if (pattern()->lengths[sel])
                snprintf(buf, sizeof buf, "%d", pattern()->lengths[sel]);
            else
                strcpy(buf, "AUTO");
        } else if (detail_page == LOCK_PAGE) {
            name = engine_param_def(tr->sound, i)->name;
            locked = v->lock_sound == tr->sound && (v->lock_mask & (1 << i));
            int value = locked ? v->locks[i] : tr->param[i];
            engine_param_text(tr->sound, i, value, buf, sizeof buf);
        } else {
            switch (i) {
            case 0:
                note_name(v->note, buf, sizeof buf);
                if (engine_is_drum(tr->sound))
                    strcpy(buf, "-");
                break;
            case 1: snprintf(buf, sizeof buf, "%d", v->velocity); break;
            case 2:
                snprintf(buf, sizeof buf, "%d%%", v->gate);
                if (!v->gate)
                    strcpy(buf, "AUTO");
                break;
            case 3: snprintf(buf, sizeof buf, "%d%%", v->chance); break;
            case 4: snprintf(buf, sizeof buf, "x%d", v->repeats); break;
            }
        }
        lv_obj_set_x(values[i], detail_page == BASIC && i == 1 ? 92 : 82);
        lv_label_set_text(detail_names[i], name);
        lv_label_set_text(values[i], buf);
        lv_obj_set_style_text_color(detail_names[i], lv_color_hex(locked ? C_ON : C_DIM), 0);
        lv_obj_set_style_text_color(values[i], lv_color_hex(locked || (i == field && detail_page != LOCK_PAGE) ? C_ON : C_TEXT), 0);
        lv_obj_set_style_bg_color(detail_rows[i], lv_color_hex(i == field ? C_SELECTED : C_PANEL), 0);
    }
}

static void show_editor(void)
{
    show_bank();
    show_detail();
    char buf[32], name[8];
    snprintf(buf, sizeof buf, "%d STEPS", pattern()->length);
    lv_label_set_text(length_lbl, buf);
    snprintf(buf, sizeof buf, "BAR %d/%d", page + 1, pattern()->length / ENGINE_BAR);
    lv_label_set_text(page_lbl, buf);
    int index = page * ENGINE_BAR + cursor;
    note_name(cell()->note, name, sizeof name);
    snprintf(buf, sizeof buf, "%02d  %s", index + 1, name);
    lv_label_set_text(note_lbl, note_mode ? buf : "NOTE");
    lv_obj_set_style_bg_color(lv_obj_get_parent(note_lbl), lv_color_hex(note_mode ? C_SELECTED : C_BUTTON), 0);
}

static void show_transport(void)
{
    char buf[32];
    lv_label_set_text(play_lbl, eng->playing ? LV_SYMBOL_STOP : LV_SYMBOL_PLAY);
    snprintf(buf, sizeof buf, "%d BPM", eng->tempo);
    lv_label_set_text(tempo_lbl, buf);
    snprintf(buf, sizeof buf, "SWING %d%%", eng->swing);
    lv_label_set_text(swing_lbl, buf);
}

static int row_count(void)
{
    return 1 + engine_param_count(eng->tracks[sel].sound);
}

/* 右の欄の段：名前、値、選んだ段の色 */
static void show_rows(void)
{
    const track_t *tr = &eng->tracks[sel];
    int n = row_count();
    if (sel_row >= n)
        sel_row = 0;
    for (int i = 0; i < PANEL_ROWS; i++) {
        lv_obj_set_hidden(prow[i], i >= n);
        if (i >= n)
            continue;
        char buf[24];
        if (i == 0) {
            lv_label_set_text(prow_name[i], "VOLUME");
            snprintf(buf, sizeof buf, "%d", tr->volume);
        } else {
            lv_label_set_text(prow_name[i], engine_param_def(tr->sound, i - 1)->name);
            engine_param_text(tr->sound, i - 1, tr->param[i - 1], buf, sizeof buf);
        }
        lv_label_set_text(prow_value[i], buf);
        lv_obj_set_style_bg_color(prow[i], lv_color_hex(i == sel_row ? C_SELECTED : C_PANEL), 0);
    }
}

static void show_tools(void)
{
    if (lv_obj_is_hidden(tools))
        return;
    char text[48];
    if (all_tracks)
        strcpy(text, "ALL TRACKS");
    else
        snprintf(text, sizeof text, "T%d   %s", sel + 1, engine_track_name(eng->tracks[sel].sound));
    lv_label_set_text(scope_lbl, text);
    int values[] = {range_start + 1, range_end + 1, density};
    for (int i = 0; i < 3; i++) {
        snprintf(text, sizeof text, i == 2 ? "%d%%" : "%d", values[i]);
        lv_label_set_text(range_values[i], text);
        lv_obj_set_style_text_color(range_values[i], lv_color_hex(range_field == i ? C_ON : C_TEXT), 0);
    }
}

static void show_selected(void)
{
    char buf[64];
    const track_t *tr = &eng->tracks[sel];
    show_tools();
    lv_label_set_text(sel_lbl, engine_track_name(tr->sound));
    show_rows();
    show_editor();
    bool smp = tr->sound == SAMPLER;
    if (smp) {
        if (recording && rec_track == sel)
            snprintf(buf, sizeof buf, "recording ...");
        else if (tr->sample.data && paths[sel][0])
            snprintf(buf, sizeof buf, "%s", sample_basename(paths[sel]));
        else
            snprintf(buf, sizeof buf, "(empty)");
    } else {
        snprintf(buf, sizeof buf, "%s", tr->sound == MIDI_OUT ?
                 (eng->midi ? "MIDI connected" : "No MIDI output") : "Internal synth");
    }
    lv_label_set_text(sample_lbl, buf);
    lv_obj_set_hidden(rec_btn, !smp);
    lv_obj_set_hidden(load_prev_btn, !smp);
    lv_obj_set_hidden(load_next_btn, !smp);
    lv_obj_set_style_bg_color(rec_btn, lv_color_hex(recording ? C_RED : C_BUTTON), 0);
    lv_label_set_text(rec_lbl, recording ? "STOP" : "REC");
}

static void show_all(void)
{
    for (int t = 0; t < ENGINE_TRACKS; t++)
        show_track(t);
    show_transport();
    show_selected();
}

void loop_view_set_status(const char *s)
{
    lv_label_set_text(status_lbl, s ? s : "");
    if (wave_hint && !lv_obj_is_hidden(wave_panel))
        lv_label_set_text(wave_hint, s ? s : "");
    status_left = STATUS_MS;
}

static void changed(void)
{
    dirty = true;
    save_left = SAVE_DELAY_MS;
}

/* ---- サンプル ---- */

/* path の .wav を、トラック t に入れる。入れたら true */
static bool load_sample(int t, const char *path, bool restore)
{
    int frames;
    float *data = sample_load_wav(path, &frames);
    if (!data)
        return false;
    audio_lock();
    float *old = engine_set_sample(eng, t, data, frames);
    if (!restore)
        eng->tracks[t].trim_in = eng->tracks[t].trim_out = 0;
    audio_unlock();
    free(old);
    if (!restore)
        snprintf(paths[t], PROJECT_PATH_MAX, "%s", path);
    return true;
}

/* Recordings の .wav を、いまの次（dir > 0）か前に替える */
static void step_sample(int dir)
{
    if (eng->tracks[sel].sound != SAMPLER) {
        loop_view_set_status("Select SAMPLE first");
        return;
    }
    static char names[SAMPLE_LIST_MAX][SAMPLE_NAME_MAX];
    int n = sample_list(opt.sample_dir, names, SAMPLE_LIST_MAX);
    if (n == 0) {
        char msg[700];
        snprintf(msg, sizeof msg, "No .wav in %s", opt.sample_dir);
        loop_view_set_status(msg);
        return;
    }
    int cur = -1;
    const char *now = paths[sel][0] ? sample_basename(paths[sel]) : "";
    for (int i = 0; i < n; i++)
        if (strcmp(names[i], now) == 0)
            cur = i;
    int next = cur < 0 ? 0 : (cur + (dir > 0 ? 1 : n - 1)) % n;
    char path[PROJECT_PATH_MAX];
    snprintf(path, sizeof path, "%s%s%s", opt.sample_dir,
#if defined(_WIN32)
             "\\",
#else
             "/",
#endif
             names[next]);
    if (load_sample(sel, path, false)) {
        char msg[160];
        snprintf(msg, sizeof msg, "Loaded %s (%d/%d)", names[next], next + 1, n);
        loop_view_set_status(msg);
        audio_lock();
        engine_trigger(eng, sel);
        audio_unlock();
        changed();
    } else {
        loop_view_set_status("Cannot read it (16-bit PCM .wav only)");
    }
    show_track(sel);
    show_selected();
}

/* Keep the loaded WAV intact. Commit the eight replacements together only
 * after every allocation has succeeded. */
static bool map_eight(const float *source, int frames, int start, int end, const char *path)
{
    if (!source || !path[0] || end - start < ENGINE_TRACKS)
        return false;
    char shared[PROJECT_PATH_MAX];
    snprintf(shared, sizeof shared, "%s", path);
    float *data[ENGINE_TRACKS], *old[ENGINE_TRACKS];
    for (int i = 0; i < ENGINE_TRACKS; i++) {
        data[i] = malloc((size_t)frames * sizeof(float));
        if (!data[i]) {
            while (i > 0)
                free(data[--i]);
            return false;
        }
        memcpy(data[i], source, (size_t)frames * sizeof(float));
    }
    audio_lock();
    engine_map_slices(eng, data, frames, start, end, old);
    audio_unlock();
    for (int i = 0; i < ENGINE_TRACKS; i++) {
        free(old[i]);
        snprintf(paths[i], PROJECT_PATH_MAX, "%s", shared);
    }
    wave_slice = sel_row = 0;
    changed();
    show_all();
    rebuild_wave();
    return true;
}

static void start_recording(bool mix, bool split)
{
    if (!split && eng->tracks[sel].sound != SAMPLER) {
        loop_view_set_status("Select SAMPLE first");
        return;
    }
    if (!rec_buf)
        rec_buf = malloc(sizeof(float) * ENGINE_SAMPLE_MAX);
    if (!rec_buf) {
        loop_view_set_status("No recording memory");
        return;
    }
    if (mix) {
        if (audio_failed()) {
            loop_view_set_status("No audio output");
            return;
        }
        audio_lock();
        engine_start_capture(eng, rec_buf, ENGINE_SAMPLE_MAX);
        if (!eng->playing)
            engine_play(eng);
        audio_unlock();
        show_transport();
    } else if (opt.mic_tone > 0.0) {
        mic_open_tone(opt.mic_tone);
    } else if (!mic_open(opt.mic_device)) {
        loop_view_set_status("No microphone");
        return;
    }
    recording = true;
    mix_record = mix;
    split_record = split;
    rec_track = sel;
    rec_frames = 0;
    rec_shown_ms = UINT32_MAX;
    show_selected();
    refresh_wave();
}

static void stop_recording(void)
{
    if (!recording)
        return;
    recording = false;
    if (mix_record) {
        audio_lock();
        rec_frames = engine_stop_capture(eng);
        audio_unlock();
    } else {
        mic_close();
    }
    show_selected();
    refresh_wave();
    int n = rec_frames;
    if (mix_record) {
        /* Preserve the exact start of the mix, including leading rests. */
        float peak = 0;
        for (int i = 0; i < n; i++)
            peak = fmaxf(peak, fabsf(rec_buf[i]));
        if (peak < 0.00001f)
            n = 0;
    } else {
        n = sample_trim_normalize(rec_buf, rec_frames);
    }
    if (n < ENGINE_RATE / 50) {
        loop_view_set_status("Nothing recorded");
        return;
    }
    sample_make_dir(opt.sample_dir);
    char name[SAMPLE_NAME_MAX], path[PROJECT_PATH_MAX];
    bool saved = false;
    if (sample_new_name(opt.sample_dir, time(NULL), name, sizeof name)) {
#if defined(_WIN32)
        int size = snprintf(path, sizeof path, "%s\\%s", opt.sample_dir, name);
#else
        int size = snprintf(path, sizeof path, "%s/%s", opt.sample_dir, name);
#endif
        saved = size >= 0 && size < (int)sizeof path && sample_save_wav(path, rec_buf, n, ENGINE_RATE);
    }
    if (!saved && split_record) {
        loop_view_set_status("Could not save WAV. Tracks unchanged.");
        return;
    }
    if (split_record) {
        bool ok = map_eight(rec_buf, n, 0, n, path);
        loop_view_set_status(ok ? "Recorded and mapped to tracks 1-8" : "WAV saved, mapping failed");
        return;
    }
    /* Use the same WAV normalization now and when reopening a project. */
    if (!saved || !load_sample(rec_track, path, false)) {
        float *data = malloc(sizeof(float) * (size_t)n);
        if (!data) {
            loop_view_set_status(saved ? "WAV saved, no memory" : "No memory for recording");
            return;
        }
        memcpy(data, rec_buf, sizeof(float) * (size_t)n);
        audio_lock();
        float *old = engine_set_sample(eng, rec_track, data, n);
        eng->tracks[rec_track].trim_in = eng->tracks[rec_track].trim_out = 0;
        audio_unlock();
        free(old);
        snprintf(paths[rec_track], PROJECT_PATH_MAX, "%s", saved ? path : "");
    }
    if (!mix_record) {
        audio_lock();
        engine_trigger(eng, rec_track);
        audio_unlock();
    }
    char msg[160];
    snprintf(msg, sizeof msg, "Recorded %.1f s  %s", n / (double)ENGINE_RATE, saved ? name : "WAV not saved");
    loop_view_set_status(msg);
    changed();
    wave_slice = 0;
    show_track(rec_track);
    show_selected();
    rebuild_wave();
}

static void record_step(uint32_t dt_ms)
{
    if (!recording)
        return;
    int limit = mix_record ? ENGINE_SAMPLE_MAX : REC_MAX_FRAMES;
    if (mix_record) {
        audio_lock();
        rec_frames = eng->captured;
        audio_unlock();
        if (audio_failed()) {
            stop_recording();
            return;
        }
    } else {
        static int16_t chunk[4096];
        int n;
        uint32_t give = dt_ms;
        while ((n = mic_read(chunk, (int)(sizeof chunk / sizeof chunk[0]), give)) > 0) {
            give = 0;
            for (int i = 0; i < n && rec_frames < limit; i++)
                rec_buf[rec_frames++] = chunk[i] / 32768.0f;
        }
        if (n < 0) {
            stop_recording();
            loop_view_set_status("The microphone stopped");
            return;
        }
    }
    uint32_t ms = (uint32_t)((int64_t)rec_frames * 1000 / ENGINE_RATE);
    if (ms / 100 != rec_shown_ms / 100) {
        rec_shown_ms = ms;
        char msg[80];
        snprintf(msg, sizeof msg, "%s  %.1f / %d s   (R to stop)", mix_record ? "MIX" : "REC",
                 ms / 1000.0, limit / ENGINE_RATE);
        loop_view_set_status(msg);
    }
    if (rec_frames >= limit)
        stop_recording();
}

/* ---- 操作 ---- */

static void select_track(int t, bool audition)
{
    if (t < 0 || t >= ENGINE_TRACKS)
        return;
    int old = sel;
    sel = t;
    if (engine_is_drum(eng->tracks[t].sound))
        note_mode = false;
    show_track(old);
    show_track(sel);
    show_selected();
    if (audition) {
        audio_lock();
        engine_trigger(eng, t);
        audio_unlock();
    }
}

static void toggle_step(int t, int s)
{
    int index = page * ENGINE_BAR + s;
    int old = cursor;
    cursor = s;
    step_t *v = &pattern()->cells[t][index];
    audio_lock();
    if (!editing && (!note_mode || !v->on)) {
        remember();
        v->on = !v->on;
        changed();
    }
    if (v->on && !eng->playing)
        engine_preview(eng, t, *v);
    audio_unlock();
    show_editor();
    show_cell(t, old);
    show_cell(t, s);
}

static void toggle_mute(int t)
{
    audio_lock();
    eng->tracks[t].mute = !eng->tracks[t].mute;
    audio_unlock();
    show_track(t);
    changed();
}

/* 右の欄の段 row の値を、dir（−1 か ＋1）の向きに 1 刻み変える。止まっていれば、鳴らして聴かせる */
static void change_row(int row, int dir)
{
    if (row < 0 || row >= row_count())
        return;
    sel_row = row;
    track_t *tr = &eng->tracks[sel];
    audio_lock();
    if (row == 0) {
        int v = tr->volume + 5 * dir;
        tr->volume = v < 0 ? 0 : v > ENGINE_VOLUME_MAX ? ENGINE_VOLUME_MAX : v;
    } else {
        const param_def_t *d = engine_param_def(tr->sound, row - 1);
        engine_set_param(eng, sel, row - 1, tr->param[row - 1] + d->step * dir);
    }
    if (!eng->playing)
        engine_trigger(eng, sel);
    audio_unlock();
    show_rows();
    changed();
}

static void select_row(int row)
{
    if (row < 0 || row >= row_count())
        return;
    sel_row = row;
    show_rows();
}

static void toggle_help(bool show)
{
    lv_obj_set_hidden(help_box, !show);
}

static void set_tempo(int bpm)
{
    audio_lock();
    engine_set_tempo(eng, bpm);
    audio_unlock();
    show_transport();
    changed();
}

static void set_swing(int sw)
{
    audio_lock();
    engine_set_swing(eng, sw);
    audio_unlock();
    show_transport();
    changed();
}

static void toggle_play(void)
{
    audio_lock();
    if (eng->playing)
        engine_stop(eng);
    else
        engine_play(eng);
    audio_unlock();
    show_transport();
}

static void clear_track(void)
{
    audio_lock();
    remember();
    for (int i = 0; i < ENGINE_STEPS; i++)
        pattern()->cells[sel][i].on = false;
    audio_unlock();
    show_track(sel);
    show_editor();
    changed();
    loop_view_set_status("Cleared the steps");
}

static void change_note(int delta)
{
    track_t *tr = &eng->tracks[sel];
    if (engine_is_drum(tr->sound)) {
        loop_view_set_status("Select SAMPLE, BASS, LEAD or MIDI");
        return;
    }
    int note = cell()->note + delta;
    if (note < 0 || note > 127)
        return;
    note_mode = true;
    audio_lock();
    remember();
    cell()->note = (uint8_t)note;
    cell()->on = true;
    if (!eng->playing)
        engine_preview(eng, sel, *cell());
    audio_unlock();
    show_editor();
    show_cell(sel, cursor);
    changed();
}

static void change_sound(int dir)
{
    if (recording && rec_track == sel) {
        loop_view_set_status("Stop recording first");
        return;
    }
    int pos = 0;
    while (pos < SOUND_COUNT && engine_sound_order[pos] != eng->tracks[sel].sound)
        pos++;
    int sound = engine_sound_order[(pos + dir + SOUND_COUNT) % SOUND_COUNT];
    audio_lock();
    engine_set_sound(eng, sel, sound);
    audio_unlock();
    sel_row = 0;
    note_mode = false;
    show_track(sel);
    show_selected();
    changed();
}

/* dir == 0 is the value button: reset timing or toggle a parameter lock. */
static void edit_rhythm(int row, int dir)
{
    step_t v = *cell();
    int n = pattern()->lengths[sel];
    bool length = detail_page == TIME_PAGE && row == 2;
    if (length) {
        if (!dir)
            n = 0;
        else {
            n = !n && dir > 0 ? 1 : track_length(pattern(), sel) + dir;
            if (n < 1 || n > pattern()->length)
                return;
        }
    } else if (detail_page == TIME_PAGE) {
        if (row == 0) {
            int timing = dir ? v.timing + dir : 0;
            if (timing < -20 || timing > 20)
                return;
            v.timing = timing;
        } else {
            int every = dir ? (v.every ? v.every : 1) + dir : 1;
            if (every < 1 || every > 8)
                return;
            v.every = every == 1 ? 0 : every;
        }
    } else {
        const track_t *t = &eng->tracks[sel];
        const param_def_t *d = engine_param_def(t->sound, row);
        if (!d)
            return;
        if (v.lock_sound != t->sound) {
            v.lock_sound = t->sound;
            v.lock_mask = 0;
        }
        int bit = 1 << row;
        if (!dir && (v.lock_mask & bit))
            v.lock_mask &= ~bit;
        else {
            int value = (v.lock_mask & bit ? v.locks[row] : t->param[row]) + dir * d->step;
            if (value < d->min || value > d->max)
                return;
            v.locks[row] = value;
            v.lock_mask |= bit;
        }
    }
    field = row;
    audio_lock();
    remember();
    if (length)
        pattern()->lengths[sel] = n;
    else {
        *cell() = v;
        if (v.on && !eng->playing)
            engine_preview(eng, sel, v);
    }
    audio_unlock();
    show_editor();
    show_track(sel);
    changed();
}

static void edit_field(int row, int dir)
{
    if (row >= detail_count())
        return;
    if (detail_page != BASIC) {
        edit_rhythm(row, dir);
        return;
    }
    if (!dir) {
        field = row;
        show_detail();
        return;
    }
    if (row == 0 && engine_is_drum(eng->tracks[sel].sound)) {
        loop_view_set_status("Drum pitch uses TUNE");
        return;
    }
    step_t next = *cell();
    uint8_t *fields[] = {&next.note, &next.velocity, &next.gate, &next.chance, &next.repeats};
    const int min[] = {0, 1, 0, 0, 1};
    const int max[] = {127, 127, 100, 100, 8};
    const int delta[] = {1, 1, 5, 5, 1};
    int value = *fields[row] + delta[row] * dir;
    if (value < min[row] || value > max[row])
        return;
    field = row;
    *fields[row] = (uint8_t)value;
    next.on = true;
    audio_lock();
    remember();
    *cell() = next;
    if (!eng->playing)
        engine_preview(eng, sel, next);
    audio_unlock();
    show_editor();
    show_cell(sel, cursor);
    changed();
}

static void finish_edit(void)
{
    if (page * ENGINE_BAR >= pattern()->length)
        page = 0;
    shown_step = -2;
    lv_obj_set_hidden(bank, true);
    show_all();
    changed();
}

static void copy_selection(copy_kind_t kind)
{
    copy_pattern(&clip, pattern(), kind, sel, page * ENGINE_BAR + cursor);
    lv_obj_set_hidden(bank, true);
    const char *messages[] = {"", "Copied step", "Copied bar", "Copied track", "Copied pattern"};
    loop_view_set_status(messages[kind]);
}

static void paste_selection(void)
{
    if (clip.kind == COPY_NONE) {
        loop_view_set_status("Clipboard empty");
        return;
    }
    audio_lock();
    remember();
    paste_pattern(&clip, pattern(), sel, page * ENGINE_BAR + cursor);
    audio_unlock();
    finish_edit();
    loop_view_set_status("Pasted");
}

static void undo_edit(bool redo)
{
    audio_lock();
    bool ok = restore_pattern(&histories[eng->selected], pattern(), redo);
    audio_unlock();
    if (ok)
        finish_edit();
    loop_view_set_status(ok ? (redo ? "Redone" : "Undone") : "No more history");
}

static int key_index(const char *row, uint32_t key)
{
    const char *p = strchr(row, (int)key);
    return (key != 0 && p) ? (int)(p - row) : -1;
}

#define WAVE_WIDTH 1888
#define WAVE_HEIGHT 172
#define WAVE_BARS (WAVE_WIDTH / 2)
static uint8_t peaks[WAVE_BARS];

static bool wave_region(int *start, int *end)
{
    const track_t *tr = &eng->tracks[sel];
    return tr->sound == SAMPLER && engine_region(tr, 0, start, end);
}

static void draw_wave(lv_event_t *event)
{
    int start, end;
    if (!wave_region(&start, &end))
        return;
    const int n = eng->tracks[sel].sample.frames;
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(wave_plot, &area);
    int mid = area.y1 + WAVE_HEIGHT / 2;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    for (int i = 0; i < WAVE_BARS; i++) {
        int pos = i * n / WAVE_BARS;
        int part = pos >= start && pos < end ? 1 + (pos - start) * 8 / (end - start) : 0;
        uint32_t color = !part ? C_FAINT : part == wave_slice ? C_ON : (part & 1) ? C_TEXT : C_DIM;
        int x = area.x1 + 2 * i;
        int h = peaks[i];
        lv_area_t bar = {x, mid - h, x + 1, mid + h};
        d.bg_color = lv_color_hex(color);
        lv_draw_rect(layer, &d, &bar);
    }
    for (int i = 0; i <= ENGINE_TRACKS; i++) {
        int pos = start + (end - start) * i / ENGINE_TRACKS;
        int x = area.x1 + pos * (WAVE_WIDTH - 1) / n;
        bool edge = i == 0 || i == ENGINE_TRACKS;
        d.bg_color = lv_color_hex(edge ? C_ON : C_FAINT);
        lv_area_t line = {x, area.y1, x + (edge && x < area.x2), area.y2};
        lv_draw_rect(layer, &d, &line);
    }
}

static void refresh_wave(void)
{
    if (!wave_panel || lv_obj_is_hidden(wave_panel))
        return;
    const track_t *t = &eng->tracks[sel];
    int first = 0, end = 0;
    bool loaded = wave_region(&first, &end);
    lv_obj_set_hidden(wave_empty, loaded);
    lv_label_set_text(wave_empty, t->sound == SAMPLER ?
                      "Record from the mic or mix, or use J / K to load a WAV." :
                      "Choose SAMPLE on this track to load or record audio.");
    char text[160];
    snprintf(text, sizeof text, "T%d   %s   %s", sel + 1, engine_track_name(t->sound),
             loaded ? sample_basename(paths[sel]) : t->sound == SAMPLER ? "Empty" : "Select SAMPLE to edit audio");
    lv_label_set_text(wave_info, text);
    snprintf(text, sizeof text, "CHOKE  %d", t->choke);
    lv_label_set_text(wave_choke, t->choke ? text : "CHOKE  OFF");
    snprintf(text, sizeof text, "IN   %.3f s", first / (double)ENGINE_RATE);
    lv_label_set_text(wave_in, text);
    snprintf(text, sizeof text, "OUT   %.3f s", end / (double)ENGINE_RATE);
    lv_label_set_text(wave_out, text);
    lv_obj_set_style_text_color(wave_in, lv_color_hex(edit_end ? C_DIM : C_ON), 0);
    lv_obj_set_style_text_color(wave_out, lv_color_hex(edit_end ? C_ON : C_DIM), 0);
    snprintf(text, sizeof text, "STEP %d   %s%d", page * ENGINE_BAR + cursor + 1,
             wave_slice ? "SET S" : "CLEAR S", wave_slice ? wave_slice : cell()->slice);
    if (!wave_slice && !cell()->slice)
        snprintf(text, sizeof text, "STEP %d   FULL", page * ENGINE_BAR + cursor + 1);
    lv_label_set_text(wave_step, text);
    lv_label_set_text(wave_transport, eng->playing ? "STOP" : "PLAY");
    for (int i = 0; i < ENGINE_TRACKS; i++) {
        lv_obj_set_style_bg_color(lv_obj_get_parent(wave_pads[i]),
            lv_color_hex(i + 1 == wave_slice ? C_ON : C_BUTTON), 0);
        lv_obj_set_style_text_color(wave_pads[i], lv_color_hex(i + 1 == wave_slice ? C_BG : C_TEXT), 0);
    }
    const char *names[] = {"MIC REC", "MIX REC", "MIC x8"};
    for (int i = 0; i < 3; i++) {
        bool active = recording && i == (mix_record ? 1 : split_record ? 2 : 0);
        lv_label_set_text(wave_buttons[i], active ? "STOP REC" : names[i]);
        lv_obj_set_style_bg_color(lv_obj_get_parent(wave_buttons[i]), lv_color_hex(active ? C_RED : C_BUTTON), 0);
    }
    lv_obj_invalidate(wave_plot);
}

static void rebuild_wave(void)
{
    if (!wave_panel || lv_obj_is_hidden(wave_panel))
        return;
    const sample_t *sample = &eng->tracks[sel].sample;
    int first, end;
    if (wave_region(&first, &end)) {
        for (int i = 0; i < WAVE_BARS; i++) {
            int begin = i * sample->frames / WAVE_BARS;
            int limit = (i + 1) * sample->frames / WAVE_BARS;
            float peak = fabsf(sample->data[begin]);
            for (int j = begin + 1; j < limit; j++)
                peak = fmaxf(peak, fabsf(sample->data[j]));
            peaks[i] = (uint8_t)(peak * (WAVE_HEIGHT / 2 - 1));
        }
    }
    refresh_wave();
}

static void set_trim(int pos)
{
    int first, end;
    if (recording || wave_confirm || !wave_region(&first, &end))
        return;
    track_t *t = &eng->tracks[sel];
    int n = t->sample.frames;
    int gap = n < ENGINE_TRACKS ? n : ENGINE_TRACKS;
    if (edit_end)
        end = pos < first + gap ? first + gap : pos > n ? n : pos;
    else
        first = pos < 0 ? 0 : pos > end - gap ? end - gap : pos;
    audio_lock();
    t->trim_in = first;
    t->trim_out = end == n ? 0 : end;
    audio_unlock();
    changed();
    refresh_wave();
}

static void drag_wave(lv_event_t *event)
{
    int first, end;
    if (recording || wave_confirm || !wave_region(&first, &end))
        return;
    lv_point_t point;
    lv_indev_get_point(lv_indev_active(), &point);
    lv_area_t area;
    lv_obj_get_coords(wave_plot, &area);
    int x = point.x < area.x1 ? 0 : point.x > area.x2 ? WAVE_WIDTH - 1 : point.x - area.x1;
    int pos = x * eng->tracks[sel].sample.frames / (WAVE_WIDTH - 1);
    if (lv_event_get_code(event) == LV_EVENT_PRESSED)
        edit_end = pos > (first + end) / 2;
    set_trim(pos);
}

static void wave_play(int slice)
{
    int first, end;
    if (!wave_region(&first, &end) || (slice && end - first < ENGINE_TRACKS)) {
        loop_view_set_status("Load or record a sample first");
        return;
    }
    wave_slice = slice;
    step_t v = STEP_DEFAULT;
    v.slice = slice;
    audio_lock();
    engine_preview(eng, sel, v);
    audio_unlock();
    refresh_wave();
}

static void wave_key(uint32_t key)
{
    int first, end;
    bool loaded = wave_region(&first, &end);
    if (wave_confirm) {
        int action = wave_confirm;
        wave_confirm = 0;
        lv_obj_set_hidden(wave_ok, true);
        if (key != KEYS_ENTER) {
            loop_view_set_status("Cancelled");
            return;
        }
        if (action == 'd') {
            start_recording(false, true);
        } else if (loaded) {
            const sample_t *s = &eng->tracks[sel].sample;
            bool ok = map_eight(s->data, s->frames, first, end, paths[sel]);
            loop_view_set_status(ok ? "Mapped to tracks 1-8" : "Could not map slices");
        }
        return;
    }
    if (recording && (key == 'R' || key == 'b' || key == 'd' || key == KEYS_ESC)) {
        stop_recording();
        return;
    }
    if (key == ' ') {
        toggle_play();
        refresh_wave();
        return;
    }
    int pad = key < 128 ? key_index("qwertyui", key) : -1;
    if (pad >= 0 || key == 'p') {
        wave_play(pad + 1);
        return;
    }
    if (recording)
        return;
    switch (key) {
    case KEYS_ESC: case KEYS_TAB:
        lv_obj_set_hidden(wave_panel, true);
        show_all();
        break;
    case 'R': case 'b':
        start_recording(key == 'b', false);
        break;
    case 'J': case 'K':
        step_sample(key == 'J' ? -1 : 1);
        wave_slice = 0;
        rebuild_wave();
        break;
    case 'c':
        audio_lock();
        eng->tracks[sel].choke = (eng->tracks[sel].choke + 1) % (ENGINE_TRACKS + 1);
        audio_unlock();
        changed();
        refresh_wave();
        break;
    case 'a': case 'd':
        if (key == 'a' && (!loaded || end - first < ENGINE_TRACKS)) {
            loop_view_set_status("Load or record a sample first");
            break;
        }
        wave_confirm = (int)key;
        lv_obj_set_hidden(wave_ok, false);
        loop_view_set_status(key == 'a' ? "Replace all 8 sounds with slices?  CONFIRM / Esc"
                                        : "Record and replace all 8 sounds?  CONFIRM / Esc");
        break;
    case 's':
        if (!loaded || (wave_slice && end - first < ENGINE_TRACKS))
            break;
        audio_lock();
        remember();
        cell()->slice = wave_slice;
        if (wave_slice)
            cell()->on = true;
        audio_unlock();
        changed();
        refresh_wave();
        loop_view_set_status(wave_slice ? "Slice assigned to step" : "Step uses full trim");
        break;
    case 'v': case 'n':
        edit_end = key == 'n';
        refresh_wave();
        break;
    case '.': case '/': case KEYS_LEFT: case KEYS_RIGHT:
        if (loaded) {
            int delta = key == '.' || key == '/' ? ENGINE_RATE / 1000 : 1;
            set_trim((edit_end ? end : first) + (key == '.' || key == KEYS_LEFT ? -delta : delta));
        }
        break;
    case 'f':
        if (loaded) {
            audio_lock();
            eng->tracks[sel].trim_in = eng->tracks[sel].trim_out = 0;
            audio_unlock();
            changed();
            refresh_wave();
        }
        break;
    }
}

static void range_key(uint32_t key)
{
    int length = pattern()->length;
    if (key == KEYS_ESC || key == 'X') {
        lv_obj_set_hidden(tools, true);
        return;
    }
    if (key == 'a')
        all_tracks = !all_tracks;
    else if (key == 'b') {
        range_start = page * ENGINE_BAR;
        range_end = range_start + ENGINE_BAR - 1;
    } else if (key == 'p') {
        range_start = 0;
        range_end = length - 1;
    } else if (key == KEYS_ENTER)
        range_field = (range_field + 1) % 3;
    else if (key == 'q' || key == 'w' || key == 'r') {
        audio_lock();
        remember();
        int track = all_tracks ? -1 : sel;
        if (key == 'r')
            random_steps(pattern(), track, range_start, range_end, density, &random_seed);
        else
            shift_steps(pattern(), track, range_start, range_end, key == 'q' ? -1 : 1);
        audio_unlock();
        lv_obj_set_hidden(tools, true);
        finish_edit();
        loop_view_set_status(key == 'r' ? "Randomized" : "Shifted");
        return;
    } else {
        int delta;
        if (key >= KEY_RANGE_DN && key < KEY_RANGE_DN + 3) {
            range_field = (int)key - KEY_RANGE_DN;
            delta = -1;
        } else if (key >= KEY_RANGE_UP && key < KEY_RANGE_UP + 3) {
            range_field = (int)key - KEY_RANGE_UP;
            delta = 1;
        } else if (key == '.' || key == '/')
            delta = key == '.' ? -1 : 1;
        else
            return;
        if (range_field == 0 && range_start + delta >= 0 && range_start + delta <= range_end)
            range_start += delta;
        if (range_field == 1 && range_end + delta >= range_start && range_end + delta < length)
            range_end += delta;
        if (range_field == 2 && density + delta * 5 >= 0 && density + delta * 5 <= 100)
            density += delta * 5;
    }
    show_tools();
}

/* Mixer cells expose the same values as the track panel. Live pads do not
 * write those values, even when a project is saved while a pad is down. */
static void show_mixer(void)
{
    char buf[32];
    lv_label_set_text(mix_play, eng->playing ? LV_SYMBOL_STOP : LV_SYMBOL_PLAY);
    lv_label_set_text(mix_mute, eng->tracks[sel].mute ? "UNMUTE" : "MUTE");
    for (int r = 0; r < MIX_ROWS; r++)
        lv_obj_set_style_text_color(mix_labels[r], lv_color_hex(r == mix_row ? C_ON : C_DIM), 0);
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        const track_t *tr = &eng->tracks[t];
        snprintf(buf, sizeof buf, "%d  %s", t + 1, tr->mute ? "MUTED" : engine_track_name(tr->sound));
        lv_label_set_text(mix_titles[t], buf);
        lv_obj_set_style_bg_color(lv_obj_get_parent(mix_titles[t]),
            lv_color_hex(tr->mute ? C_RED : t == sel ? C_SELECTED : C_BUTTON), 0);
        for (int r = 0; r < MIX_ROWS; r++) {
            int param = mixer_params[r];
            int value = r ? tr->fx.value[param] : tr->volume;
            bool disabled = r && tr->sound == MIDI_OUT;
            if (disabled)
                strcpy(buf, "-");
            else if (!r)
                snprintf(buf, sizeof buf, "%d", value);
            else if (param == FX_PAN) {
                if (value)
                    snprintf(buf, sizeof buf, "%c%d", value < 0 ? 'L' : 'R', abs(value));
                else
                    strcpy(buf, "C");
            } else if (!value)
                strcpy(buf, "OFF");
            else if (param == FX_LOW || param == FX_HIGH)
                snprintf(buf, sizeof buf, "%d", fx_frequency(param, value));
            else
                snprintf(buf, sizeof buf, "%d%%", value);
            lv_obj_t *l = mix_values[r][t];
            lv_label_set_text(l, buf);
            lv_obj_set_style_text_color(l, lv_color_hex(disabled ? C_FAINT : r && value ? C_ON : C_TEXT), 0);
            lv_obj_set_style_bg_color(lv_obj_get_parent(l),
                lv_color_hex(t == sel && r == mix_row ? C_SELECTED : C_PANEL), 0);
        }
    }
}

static void hold_effects(unsigned mask)
{
    if (held_mask == mask)
        return;
    audio_lock();
    eng->held_fx = mask;
    audio_unlock();
    for (int i = 0; i < FX_PAN; i++) {
        bool down = (mask & (1u << i)) != 0;
        lv_obj_set_style_bg_color(lv_obj_get_parent(pads[i]), lv_color_hex(down ? C_ON : C_BUTTON), 0);
        lv_obj_set_style_text_color(pads[i], lv_color_hex(down ? C_BG : C_TEXT), 0);
    }
    held_mask = mask;
}

static void pad_event(lv_event_t *ev)
{
    unsigned bit = 1u << (unsigned)(uintptr_t)lv_event_get_user_data(ev);
    lv_event_code_t code = lv_event_get_code(ev);
    if (code == LV_EVENT_PRESSED)
        touch_mask |= bit;
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
        touch_mask &= ~bit;
    else
        return;
    hold_effects(touch_mask | keys_source_held(hold_keys));
}

static void change_mix(int dir)
{
    track_t *tr = &eng->tracks[sel];
    if (mix_row && tr->sound == MIDI_OUT)
        return;
    audio_lock();
    if (!mix_row) {
        int value = tr->volume + dir * 5;
        tr->volume = value < 0 ? 0 : value > 100 ? 100 : value;
    } else {
        int param = mixer_params[mix_row];
        fx_set(&tr->fx, param, dir ? tr->fx.value[param] + dir * 5 : 0);
    }
    if (!eng->playing)
        engine_trigger(eng, sel);
    audio_unlock();
    changed();
}

static void mixer_key(uint32_t key)
{
    int t;
    if (key == '>' || key == KEYS_ESC) {
        touch_mask = 0;
        hold_effects(0);
        lv_obj_set_hidden(mixer, true);
        show_all();
        return;
    }
    if (key >= KEY_MIX_CELL && key < KEY_MIX_CELL + 3 * ENGINE_TRACKS * MIX_ROWS) {
        int index = (int)key - KEY_MIX_CELL;
        int action = index % 3;
        mix_row = index / 3 / ENGINE_TRACKS;
        sel = index / 3 % ENGINE_TRACKS;
        if (action)
            change_mix(action == 1 ? -1 : 1);
    } else if (key >= 0x20 && key < 0x7f && (t = key_index(LOOP_TRACK_KEYS, key)) >= 0) {
        select_track(t, true);
    } else {
        switch (key) {
        case ' ': case KEY_PLAY: toggle_play(); break;
        case 'M': toggle_mute(sel); break;
        case KEYS_LEFT: sel = (sel + ENGINE_TRACKS - 1) % ENGINE_TRACKS; break;
        case KEYS_RIGHT: sel = (sel + 1) % ENGINE_TRACKS; break;
        case KEYS_UP: mix_row = (mix_row + MIX_ROWS - 1) % MIX_ROWS; break;
        case KEYS_DOWN: case KEYS_ENTER: mix_row = (mix_row + 1) % MIX_ROWS; break;
        case '.': change_mix(-1); break;
        case '/': change_mix(1); break;
        case KEYS_BACKSPACE: if (mix_row) change_mix(0); break;
        default: return;
        }
    }
    if (engine_is_drum(eng->tracks[sel].sound))
        note_mode = false;
    show_mixer();
}

/* LIVE / SONG */
static const char piano_keys[] = LOOP_PIANO_KEYS;
static lv_obj_t *live_page, *keys_page, *song_page, *live_play, *live_rec, *live_info, *live_msg;
static lv_obj_t *live_track[8], *piano[13], *live_params[5], *solo_btn, *hold_btn[2];
static lv_obj_t *sync_btn, *cc_num, *cc_val, *cc_ch, *mode_btn, *chain_cell[16], *slot_btn;
static bool armed, song_tab;
static unsigned live_touch, take_patterns;
static int number = 74, value = 64, channel = 1, slot, active_slot, confirm;
static const char *base_file;
static char active_file[720];
static int live_step, live_pos;
static bool live_playing;
static uint32_t clock_start, clock_count;

static void highlight(lv_obj_t *text, bool on)
{
    lv_obj_set_style_bg_color(lv_obj_get_parent(text), lv_color_hex(on ? C_ON : C_BUTTON), 0);
    lv_obj_set_style_text_color(text, lv_color_hex(on ? C_BG : C_TEXT), 0);
}

static void live_status(const char *msg)
{
    lv_label_set_text(live_msg, msg);
}

static void live_position(void)
{
    audio_lock();
    int current = eng->current, step = eng->step, pos = eng->chain_pos;
    bool playing = eng->playing;
    int tempo = eng->tempo;
    audio_unlock();
    if (live_playing && !playing)
        armed = false;
    live_playing = playing;
    live_step = step;
    live_pos = pos;
    lv_label_set_text_fmt(live_info, "%d BPM     %c   /   %03d", tempo, 'A' + current, step + 1);
    lv_label_set_text(live_play, playing ? "STOP" : "PLAY");
    highlight(live_rec, armed);
    if (song_tab) {
        for (int i = 0; i < 16; i++)
            highlight(chain_cell[i], playing && eng->mode && i < eng->chain_len && pos == i);
    }
}

static void show_live(void)
{
    static const char *scales[] = {"Chromatic", "Major", "Minor", "Min pent."};
    static const char *chords[] = {"Single", "Major", "Minor", "Dim"};
    static const char *quant[] = {"1/16", "1/8", "Loose"};
    static const char *sync[] = {"INT", "OUT", "IN"};
    static const char *modes[] = {"PATTERN", "CHAIN", "SONG"};
    lv_obj_set_hidden(keys_page, song_tab);
    lv_obj_set_hidden(song_page, !song_tab);
    lv_obj_set_hidden(lv_obj_get_parent(live_rec), song_tab);
    live_position();
    if (song_tab) {
        lv_label_set_text(mode_btn, modes[eng->mode]);
        for (int i = 0; i < 16; i++) {
            if (i < eng->chain_len)
                lv_label_set_text_fmt(chain_cell[i], "%c", 'A' + eng->chain[i]);
            else
                lv_label_set_text(chain_cell[i], "-");
        }
        lv_label_set_text_fmt(slot_btn, "Slot %02d    /    Active %02d", slot, active_slot);
        return;
    }
    for (int i = 0; i < 8; i++) {
        lv_label_set_text_fmt(live_track[i], "%d   %s%s", i + 1, engine_track_name(eng->tracks[i].sound),
                              eng->tracks[i].mute ? "  M" : "");
        highlight(live_track[i], i == sel);
    }
    char name[12];
    note_name(60 + eng->key, name, sizeof name);
    name[strlen(name) - 1] = 0;
    lv_label_set_text_fmt(live_params[0], "Key   %s", name);
    lv_label_set_text_fmt(live_params[1], "Scale   %s", scales[eng->scale]);
    lv_label_set_text_fmt(live_params[2], "Oct   %d", eng->octave);
    lv_label_set_text_fmt(live_params[3], "Chord   %s", chords[eng->chord]);
    lv_label_set_text_fmt(live_params[4], "Grid   %s", quant[eng->quantize]);
    for (int i = 0; i < 13; i++) {
        note_name(engine_key(eng, i), name, sizeof name);
        lv_label_set_text_fmt(piano[i], "%c    %s", piano_keys[i], name);
    }
    highlight(solo_btn, !!(eng->solo & (1u << sel)));
    lv_label_set_text_fmt(sync_btn, "Clock   %s", sync[eng->sync]);
    lv_label_set_text_fmt(cc_ch, "CH %d", channel);
    lv_label_set_text_fmt(cc_num, "CC %d", number);
    lv_label_set_text_fmt(cc_val, "Val %d", value);
}

static void live_holds(void)
{
    unsigned mask = live_touch | keys_source_held("mz");
    unsigned mute = mask & 1 ? 1u << sel : 0, fill = mask & 2 ? 1u << sel : 0;
    if (mute == eng->temporary && fill == eng->fill)
        return;
    audio_lock();
    eng->temporary = mute;
    eng->fill = fill;
    audio_unlock();
    highlight(hold_btn[0], mute != 0);
    highlight(hold_btn[1], fill != 0);
}

static void live_hold_event(lv_event_t *ev)
{
    unsigned bit = (unsigned)(uintptr_t)lv_event_get_user_data(ev);
    lv_event_code_t code = lv_event_get_code(ev);
    if (code == LV_EVENT_PRESSED)
        live_touch |= bit;
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
        live_touch &= ~bit;
    else
        return;
    live_holds();
}

static void live_release(void)
{
    armed = false;
    live_touch = 0;
    audio_lock();
    eng->solo = eng->temporary = eng->fill = 0;
    audio_unlock();
    highlight(hold_btn[0], false);
    highlight(hold_btn[1], false);
}

/* Record one undo entry per pattern per take. MIDI notes use the selected track. */
static uint32_t input_trigger[8];
static int input_note[8], input_channel[8];
static void live_note(int pitch, int velocity, int midi_channel)
{
    step_t v = STEP_DEFAULT;
    v.note = pitch;
    v.velocity = velocity;
    v.chord = engine_is_drum(eng->tracks[sel].sound) ? 0 : eng->chord;
    audio_lock();
    int p = eng->current, index = -1;
    if (armed && eng->playing) {
        index = engine_record_position(eng, sel, &v, &p);
        if (index >= 0) {
            if (!(take_patterns & (1u << p))) {
                remember_pattern(&histories[p], &eng->patterns[p]);
                take_patterns |= 1u << p;
            }
            eng->patterns[p].cells[sel][index] = v;
        }
    }
    engine_preview(eng, sel, v);
    if (midi_channel >= 0) {
        input_channel[sel] = midi_channel;
        input_trigger[sel] = eng->tracks[sel].triggers;
        input_note[sel] = pitch;
    }
    audio_unlock();
    char name[12], msg[96];
    note_name(pitch, name, sizeof name);
    if (index >= 0) {
        changed();
        snprintf(msg, sizeof msg, "REC   %c   /   Track %d   /   Step %d   /   %s", 'A'+p, sel+1, index+1, name);
    } else {
        snprintf(msg, sizeof msg, "Track %d     %s     Velocity %d", sel+1, name, velocity);
    }
    live_status(msg);
}

static void poll_input(void)
{
    int st, note, vel;
    for (int i = 0; i < 512 && opt.midi_in && midi_input_read(&st, &note, &vel); i++) {
        if (st >= 0xf8 && eng->sync == 2) {
            uint32_t now = lv_tick_get();
            audio_lock();
            if (st == 0xfa || st == 0xfb)
                clock_count = 0;
            if (st == 0xf8) {
                if (!clock_count)
                    clock_start = now;
                if (++clock_count == 25) {
                    uint32_t elapsed = now - clock_start;
                    if (elapsed)
                        engine_set_tempo(eng, (60000 + elapsed / 2) / elapsed);
                    clock_start = now;
                    clock_count = 1;
                }
            }
            engine_realtime(eng, st);
            audio_unlock();
            if (st != 0xf8) {
                show_transport();
                if (!lv_obj_is_hidden(live_page))
                    live_position();
            }
        } else if (!lv_obj_is_hidden(live_page) && !song_tab) {
            if ((st & 0xf0) == 0x90 && vel) {
                live_note(note, vel, st & 15);
            } else if ((st & 0xf0) == 0x80 || (st & 0xf0) == 0x90) {
                audio_lock();
                for (int t = 0; t < 8; t++) {
                    track_t *tr = &eng->tracks[t];
                    if (input_trigger[t] && input_trigger[t] == tr->triggers && input_note[t] == note &&
                        input_channel[t] == (st & 15)) {
                        engine_note_off(eng, t);
                        if (!engine_is_drum(tr->sound))
                            tr->cut_left = 48;
                        input_trigger[t] = 0;
                    }
                }
                audio_unlock();
            }
        }
    }
}

static bool save_copy(const char *path)
{
    audio_lock();
    engine_t copy = *eng;
    audio_unlock();
    return project_save(path, &copy, paths);
}

static void project_action(bool save)
{
    char file[720];
    if (!base_file) {
        live_status("Project files disabled in snapshot mode");
        return;
    }
    if (slot)
        snprintf(file, sizeof file, "%s.%02d", base_file, slot);
    else
        snprintf(file, sizeof file, "%s", base_file);
    if (dirty)
        loop_view_save();
    if (dirty) {
        live_status("Cannot save active project");
        return;
    }
    if (save) {
        if (!save_copy(file)) {
            live_status("Save failed");
            return;
        }
    } else {
        engine_t *next = malloc(sizeof *next);
        if (!next) {
            live_status("Out of memory");
            return;
        }
        engine_init(next);
        project_paths_t files = {0};
        bool ok = project_load(file, next, files);
        next->rack = fx_create();
        for (int t = 0; ok && t < 8; t++) {
            if (!files[t][0])
                continue;
            int frames;
            float *data = sample_load_wav(files[t], &frames);
            if (!data)
                ok = false;
            else
                engine_set_sample(next, t, data, frames);
        }
        if (!ok || !next->rack) {
            engine_free(next);
            free(next);
            live_status("Cannot load slot or sample. Project unchanged.");
            return;
        }
        audio_lock();
        engine_stop(eng);
        next->midi = eng->midi;
        engine_t old = *eng;
        *eng = *next;
        audio_unlock();
        free(next);
        engine_free(&old);
        memcpy(paths, files, sizeof paths);
        memset(histories, 0, sizeof histories);
        memset(input_trigger, 0, sizeof input_trigger);
        clip.kind = COPY_NONE;
        page = cursor = sel = sel_row = 0;
        editing = note_mode = false;
        shown_step = -2;
        show_all();
        show_bank();
    }
    active_slot = slot;
    snprintf(active_file, sizeof active_file, "%s", file);
    opt.project_file = active_file;
    live_status(save ? "Saved. Autosave follows this slot." : "Loaded. Autosave follows this slot.");
}

static void export_mix(void)
{
    if (!base_file)
        return;
    char name[SAMPLE_NAME_MAX], path[PROJECT_PATH_MAX];
    if (!sample_make_dir(opt.sample_dir) || !sample_new_name(opt.sample_dir, time(NULL), name, sizeof name) ||
        snprintf(path, sizeof path, "%s/%s", opt.sample_dir, name) >= (int)sizeof path) {
        live_status("Cannot create WAV file");
        return;
    }
    /* Copy settings and borrow the samples while the UI cannot replace them. */
    audio_lock();
    engine_t copy = *eng;
    audio_unlock();
    copy.rack = fx_create();
    copy.lim_env = 0;
    copy.midi = NULL;
    copy.sync = copy.solo = copy.temporary = copy.fill = copy.held_fx = 0;
    copy.capture = NULL;
    for (int t = 0; t < 8; t++) {
        track_t *tr = &copy.tracks[t];
        tr->active = false;
        tr->gate_left = 0;
        tr->fx.low = tr->fx.high = 0;
    }
    int bars = copy.patterns[copy.selected].length / ENGINE_BAR;
    if (copy.mode && copy.chain_len) {
        bars = 0;
        for (int i = 0; i < copy.chain_len; i++)
            bars += copy.patterns[copy.chain[i]].length / ENGINE_BAR;
    }
    if (copy.rack && sample_bounce(path, &copy, bars))
        lv_label_set_text_fmt(live_msg, "WAV saved     %s     /     %d bars", name, bars);
    else
        live_status("WAV export failed");
    free(copy.rack);
}

static void song_key(uint32_t key)
{
    if (key == 'S' || key == 'O') {
        if (confirm != (int)key) {
            confirm = key;
            live_status(key == 'S' ? "Save to selected slot? Press SAVE again to overwrite."
                                   : "Switch to selected slot? Press LOAD again.");
        } else {
            confirm = 0;
            project_action(key == 'S');
        }
        return;
    }
    confirm = 0;
    if (key == '[' || key == ']') {
        slot = (slot + (key == '[' ? 16 : 1)) % 17;
        live_status("Slot 00 is the original project");
    } else if (key == 'W') {
        export_mix();
    } else if ((key >= 'a' && key <= 'p') || key == KEYS_BACKSPACE || key == 'M') {
        audio_lock();
        if (eng->playing)
            engine_stop(eng);
        if (key == 'M')
            eng->mode = (eng->mode + 1) % 3;
        else if (key == KEYS_BACKSPACE) {
            if (eng->chain_len)
                eng->chain_len--;
        } else if (eng->chain_len < 16)
            eng->chain[eng->chain_len++] = key - 'a';
        audio_unlock();
        changed();
        live_status(eng->chain_len ? "CHAIN loops    /    SONG plays once" : "Empty chain plays the selected pattern");
    }
}

static void live_key(uint32_t key)
{
    if (confirm && key != (unsigned)confirm) {
        confirm = 0;
        live_status("");
    }
    if (key == '<' || key == KEYS_ESC) {
        live_release();
        lv_obj_set_hidden(live_page, true);
        show_all();
        show_bank();
        return;
    }
    if (key == KEYS_TAB || key == 0x610 || key == 0x611) {
        live_release();
        song_tab = key == KEYS_TAB ? !song_tab : key == 0x611;
        live_status(song_tab ? "A-P append    /    Backspace removes last" : "1-8 select a track    /    r records notes");
    } else if (key == ' ') {
        toggle_play();
        if (!eng->playing)
            armed = false;
        live_status(eng->playing && eng->sync == 2 ? "Waiting for MIDI clock" : "");
    } else if (song_tab) {
        song_key(key);
    } else if (key >= '1' && key <= '8') {
        select_track(key - '1', false);
        live_holds();
    } else if (key == 'r') {
        armed = !armed;
        take_patterns = 0;
        if (armed && !eng->playing && eng->sync != 2)
            toggle_play();
        live_status(armed ? "Recording notes into the playing pattern" : "Recording off");
    } else if (key == 'Z') {
        audio_lock();
        eng->solo ^= 1u << sel;
        audio_unlock();
    } else if (key == 'x') {
        toggle_mute(sel);
    } else if (key == 'c') {
        audio_lock();
        if (eng->playing)
            engine_stop(eng);
        eng->sync = (eng->sync + 1) % 3;
        clock_count = 0;
        audio_unlock();
        armed = false;
        live_status(eng->sync == 2 ? (opt.midi_in ? "External clock" : "No MIDI input") :
                    eng->sync == 1 && !eng->midi ? "No MIDI output" : "Clock changed");
    } else if (key == 'v' || key == 'b' || key == 'n' || key == ',' || key == '.' || key == '/') {
        if (key == 'v') channel = channel % 16 + 1;
        if (key == 'b') number = (number + 127) % 128;
        if (key == 'n') number = (number + 1) % 128;
        if (key == ',') value = (value + 127) % 128;
        if (key == '.') value = (value + 1) % 128;
        if (key == '/' || key == ',' || key == '.') {
            audio_lock();
            if (eng->midi)
                eng->midi(0xb0 | (channel - 1), number, value);
            audio_unlock();
            live_status(eng->midi ? "CC sent" : "No MIDI output");
        }
    } else if (key == 'q' || key == 'i' || key == 'o' || key == 'p' || key == 'l') {
        audio_lock();
        if (key == 'q') eng->key = (eng->key + 1) % 12;
        if (key == 'i') eng->scale = (eng->scale + 1) % 4;
        if (key == 'o') eng->octave = (eng->octave + 1) % 6;
        if (key == 'p') eng->chord = (eng->chord + 1) % 4;
        if (key == 'l') eng->quantize = (eng->quantize + 1) % 3;
        audio_unlock();
        changed();
    } else {
        int k = key < 128 ? key_index(piano_keys, key) : -1;
        if (k >= 0)
            live_note(engine_key(eng, k), 127, -1);
        return;
    }
    show_live();
}

static lv_obj_t *live_button(lv_obj_t *parent, int x, int y, int w, const char *s, uint32_t key)
{
    return button(parent, x, y, w, 56, &lv_font_montserrat_20, s, key, NULL);
}

static void build_live(lv_obj_t *scr)
{
    live_page = box(scr, 0, 0, SCREEN_W, SCREEN_H, C_BG, 0);
    lv_obj_set_clickable(live_page, true);
    live_button(live_page, 16, 12, 56, LV_SYMBOL_LEFT, KEYS_ESC);
    live_button(live_page, 84, 12, 140, "KEYS", 0x610);
    live_button(live_page, 234, 12, 212, "SONG / FILES", 0x611);
    live_play = live_button(live_page, 480, 12, 120, "", ' ');
    live_rec = live_button(live_page, 612, 12, 120, "REC   r", 'r');
    live_info = label(live_page, &lv_font_montserrat_20, C_ON, 762, 28, "");
    live_msg = label(live_page, &lv_font_montserrat_20, C_TEXT, 1090, 28, "");
    keys_page = box(live_page, 0, 80, SCREEN_W, 400, C_BG, 0);
    lv_obj_t *p = keys_page;
    for (int i = 0; i < 8; i++)
        live_track[i] = live_button(p, 16 + 237*i, 0, 229, "", '1'+i);
    for (int i = 0; i < 5; i++)
        live_params[i] = live_button(p, 16 + 250*i, 72, 242, "", "qiopl"[i]);
    solo_btn = live_button(p, 1276, 72, 140, "SOLO   Z", 'Z');
    live_button(p, 1426, 72, 140, "MUTE   x", 'x');
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = box(p, 1576 + 168*i, 72, 160, 56, C_BUTTON, 8);
        lv_obj_set_clickable(b, true);
        lv_obj_add_event_cb(b, live_hold_event, LV_EVENT_ALL, (void *)(uintptr_t)(1u << i));
        hold_btn[i] = label(b, &lv_font_montserrat_20, C_TEXT, 0, 0, i ? "FILL   z" : "CUT   m");
        lv_obj_center(hold_btn[i]);
    }
    label(p, &lv_font_montserrat_14, C_DIM, 16, 149,
          "q   Key           i   Scale           o   Octave           p   Chord           l   Quantize                Hold m to mute or z for a fill");
    for (int i = 0; i < 13; i++)
        piano[i] = button(p, 16 + 146*i, 178, 136, 92, &lv_font_montserrat_20, "", piano_keys[i], NULL);
    label(p, &lv_font_montserrat_14, C_DIM, 16, 295,
          "MIDI     /     c   Clock            v   Channel            b n   Controller            , .   Value            /   Send");
    sync_btn = live_button(p, 16, 328, 204, "", 'c');
    cc_ch = live_button(p, 232, 328, 140, "", 'v');
    live_button(p, 396, 328, 56, "-", 'b');
    cc_num = live_button(p, 460, 328, 142, "", 'n');
    live_button(p, 610, 328, 56, "+", 'n');
    live_button(p, 690, 328, 56, "-", ',');
    cc_val = live_button(p, 754, 328, 142, "", '/');
    live_button(p, 904, 328, 56, "+", '.');
    live_button(p, 984, 328, 174, "SEND CC", '/');
    label(p, &lv_font_montserrat_20, C_DIM, 1200, 344, opt.midi_in ? "Input connected" : "No MIDI input");
    label(p, &lv_font_montserrat_20, C_DIM, 1510, 344, eng->midi ? "Output connected" : "No MIDI output");

    song_page = box(live_page, 0, 80, SCREEN_W, 400, C_BG, 0);
    p = song_page;
    label(p, &lv_font_montserrat_20, C_TEXT, 16, 16, "PLAYBACK");
    mode_btn = live_button(p, 180, 0, 208, "", 'M');
    live_button(p, 404, 0, 180, "REMOVE", KEYS_BACKSPACE);
    label(p, &lv_font_montserrat_20, C_DIM, 620, 16,
          "M   Change mode          Chain repeats all patterns. Song stops at the end.");
    for (int i = 0; i < 16; i++) {
        char name[] = {(char)('A' + i), 0};
        chain_cell[i] = live_button(p, 16 + 118*i, 74, 110, "-", 0);
        lv_obj_set_clickable(lv_obj_get_parent(chain_cell[i]), false);
        live_button(p, 16 + 118*i, 186, 110, name, 'a'+i);
    }
    label(p, &lv_font_montserrat_14, C_DIM, 16, 154, "APPEND PATTERN    /    a - p");
    label(p, &lv_font_montserrat_14, C_DIM, 16, 282, "PROJECT    /    [ ]   Choose slot          Shift + S   Save          Shift + O   Load");
    live_button(p, 16, 328, 64, LV_SYMBOL_LEFT, '[');
    slot_btn = live_button(p, 90, 328, 310, "", ']');
    live_button(p, 410, 328, 64, LV_SYMBOL_RIGHT, ']');
    live_button(p, 500, 328, 150, "SAVE", 'S');
    live_button(p, 662, 328, 150, "LOAD", 'O');
    label(p, &lv_font_montserrat_14, C_DIM, 1120, 282, "STEREO WAV    /    Shift + W");
    live_button(p, 1120, 328, 248, "EXPORT WAV", 'W');
    label(p, &lv_font_montserrat_20, C_DIM, 1390, 344, "One pattern or one pass of the chain");
    lv_obj_set_hidden(live_page, true);
}

void loop_view_key(uint32_t key)
{
    if (!lv_obj_is_hidden(live_page)) {
        live_key(key);
        return;
    }
    if (key == '<' && lv_obj_is_hidden(wave_panel) && lv_obj_is_hidden(mixer) && !recording) {
        lv_obj_set_hidden(tools, true);
        lv_obj_set_hidden(bank, true);
        toggle_help(false);
        lv_obj_set_hidden(live_page, false);
        song_tab = false;
        live_status("1-8 select a track    /    r records notes    /    Tab changes page");
        show_live();
        return;
    }
    if (!lv_obj_is_hidden(mixer)) {
        mixer_key(key);
        return;
    }
    if (key == '>' && lv_obj_is_hidden(wave_panel) && !recording) {
        lv_obj_set_hidden(tools, true);
        lv_obj_set_hidden(bank, true);
        toggle_help(false);
        lv_obj_set_hidden(mixer, false);
        show_mixer();
        return;
    }
    if (!lv_obj_is_hidden(wave_panel)) {
        wave_key(key);
        return;
    }
    if (key == KEYS_TAB) {
        if (recording) {
            loop_view_set_status("Stop recording first");
            return;
        }
        wave_slice = cell()->slice;
        edit_end = false;
        lv_obj_set_hidden(wave_ok, true);
        lv_obj_set_hidden(wave_panel, false);
        lv_label_set_text(wave_hint, "Drag the nearest trim edge. Play a slice, then tap STEP to assign it.");
        rebuild_wave();
        return;
    }
    if (!lv_obj_is_hidden(tools)) {
        if (key == ' ' || key == KEY_PLAY)
            toggle_play();
        else
            range_key(key);
        return;
    }
    if (key == 'X') {
        toggle_help(false);
        lv_obj_set_hidden(bank, true);
        range_start = range_field = 0;
        range_end = pattern()->length - 1;
        all_tracks = false;
        if (!random_seed)
            random_seed = (uint32_t)time(NULL) ^ lv_tick_get();
        lv_obj_set_hidden(tools, false);
        show_tools();
        return;
    }
    int i;
    if (key == 'G') {
        toggle_help(false);
        lv_obj_set_hidden(bank, !lv_obj_is_hidden(bank));
        show_bank();
        return;
    }
    if (!lv_obj_is_hidden(bank)) {
        if (key >= 0x20 && key < 0x7f && (i = key_index(pattern_keys, key)) >= 0) {
            audio_lock();
            engine_select(eng, i);
            audio_unlock();
            page = cursor = 0;
            finish_edit();
            return;
        }
        switch (key) {
        case KEYS_ESC: lv_obj_set_hidden(bank, true); return;
        case 'S': copy_selection(COPY_STEP); return;
        case 'H': copy_selection(COPY_BAR); return;
        case 'A': copy_selection(COPY_TRACK); return;
        case 'W': copy_selection(COPY_PATTERN); return;
        case 'I': case 'Z': case 'U': case ' ': case KEY_PLAY: break;
        default: return;
        }
    }
    if (key == 'E' || (key == KEYS_ESC && editing && lv_obj_is_hidden(help_box))) {
        editing = !editing;
        detail_page = BASIC;
        field = engine_is_drum(eng->tracks[sel].sound) ? 1 : 0;
        show_editor();
        show_track(sel);
        return;
    }
    if (editing) {
        if ((key >= KEY_TAB && key < KEY_TAB + 3) || key == 'N') {
            detail_page = key == 'N' ? (detail_page + 1) % 3 : (int)key - KEY_TAB;
            field = 0;
            show_detail();
            return;
        }
        if (key >= KEY_RESET_ROW && key < KEY_RESET_ROW + 5) {
            edit_field((int)key - KEY_RESET_ROW, 0);
            return;
        }
        if (key == 'C' && detail_page != BASIC) {
            edit_field(field, 0);
            return;
        }
        if (key >= KEY_DETAIL_DOWN && key < KEY_DETAIL_DOWN + 5) {
            edit_field((int)key - KEY_DETAIL_DOWN, -1);
            return;
        }
        if (key >= KEY_DETAIL_UP && key < KEY_DETAIL_UP + 5) {
            edit_field((int)key - KEY_DETAIL_UP, 1);
            return;
        }
        if (key == KEYS_ENTER) {
            field = (field + 1) % detail_count();
            show_detail();
            return;
        }
        if (key == '.' || key == '/') {
            edit_field(field, key == '.' ? -1 : 1);
            return;
        }
        if (key == KEY_PASTE_STEP) {
            if (clip.kind == COPY_STEP)
                paste_selection();
            else
                loop_view_set_status("Copy a step first");
            return;
        }
        if (key == KEY_ENABLE || key == 'Q') {
            audio_lock();
            remember();
            cell()->on = !cell()->on;
            audio_unlock();
            finish_edit();
            return;
        }
    }
    if (key >= 0x20 && key < 0x7F && (i = key_index("qwertyui", key)) >= 0) {
        toggle_step(sel, i);
        return;
    }
    if (key >= 0x20 && key < 0x7F && (i = key_index("asdfghjk", key)) >= 0) {
        toggle_step(sel, 8 + i);
        return;
    }
    if (key >= 0x20 && key < 0x7F && (i = key_index(LOOP_TRACK_KEYS, key)) >= 0) {
        select_track(i, true);
        return;
    }
    if (key >= KEY_ROW_DN && key < KEY_ROW_DN + PANEL_ROWS) {
        change_row((int)(key - KEY_ROW_DN), -1);
        return;
    }
    if (key >= KEY_ROW_UP && key < KEY_ROW_UP + PANEL_ROWS) {
        change_row((int)(key - KEY_ROW_UP), +1);
        return;
    }
    if (key >= KEY_ROW_SEL && key < KEY_ROW_SEL + PANEL_ROWS) {
        select_row((int)(key - KEY_ROW_SEL));
        return;
    }
    switch (key) {
    case KEYS_ESC:
        if (!lv_obj_is_hidden(help_box))
            toggle_help(false);
        else if (quit_cb)
            quit_cb();
        break;
    case '?': case KEY_HELP:
        toggle_help(lv_obj_is_hidden(help_box));
        break;
    case KEYS_ENTER:
        select_row((sel_row + 1) % row_count());
        break;
    case ' ': case KEY_PLAY:
        toggle_play();
        break;
    case 'o': case KEYS_LEFT: case KEY_TEMPO_DN: set_tempo(eng->tempo - 1); break;
    case 'p': case KEYS_RIGHT: case KEY_TEMPO_UP: set_tempo(eng->tempo + 1); break;
    case 'O': set_tempo(eng->tempo - 10); break;
    case 'P': set_tempo(eng->tempo + 10); break;
    case 'l': case KEY_SWING_DN: set_swing(eng->swing - 1); break;
    case 'L': case KEY_SWING_UP: set_swing(eng->swing + 1); break;
    case '.': change_row(sel_row, -1); break;
    case '/': change_row(sel_row, +1); break;
    case KEYS_UP: select_track((sel + ENGINE_TRACKS - 1) % ENGINE_TRACKS, false); break;
    case KEYS_DOWN: select_track((sel + 1) % ENGINE_TRACKS, false); break;
    case 'Z': undo_edit(false); break;
    case 'U': undo_edit(true); break;
    case 'S': copy_selection(COPY_STEP); break;
    case 'H': copy_selection(COPY_BAR); break;
    case 'A': copy_selection(COPY_TRACK); break;
    case 'W': copy_selection(COPY_PATTERN); break;
    case 'I': paste_selection(); break;
    case 'T': change_sound(1); break;
    case 'Y': change_sound(-1); break;
    case 'B':
        audio_lock();
        remember();
        pattern()->length = pattern()->length == ENGINE_STEPS ? ENGINE_BAR : pattern()->length + ENGINE_BAR;
        audio_unlock();
        page %= pattern()->length / ENGINE_BAR;
        shown_step = -2;
        show_all();
        changed();
        break;
    case 'V':
        page = (page + 1) % (pattern()->length / ENGINE_BAR);
        shown_step = -2;
        show_all();
        break;
    case 'N':
        if (!note_mode && engine_is_drum(eng->tracks[sel].sound)) {
            loop_view_set_status("Select SAMPLE, BASS, LEAD or MIDI");
            break;
        }
        note_mode = !note_mode;
        show_editor();
        show_track(sel);
        break;
    case 'D': change_note(-1); break;
    case 'F': change_note(1); break;
    case 'M': toggle_mute(sel); break;
    case 'C': clear_track(); break;
    case 'R':
        if (recording)
            stop_recording();
        else
            start_recording(false, false);
        break;
    case 'K': step_sample(+1); break;
    case 'J': step_sample(-1); break;
    default:
        break;
    }
}

static void cell_cb(lv_event_t *ev)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(ev);
    int t = idx / ENGINE_BAR;
    if (t != sel)
        select_track(t, false);
    if (lv_event_get_code(ev) == LV_EVENT_LONG_PRESSED) {
        editing = true;
        detail_page = BASIC;
        field = engine_is_drum(eng->tracks[t].sound) ? 1 : 0;
    }
    toggle_step(t, idx % ENGINE_BAR);
}

static void track_cb(lv_event_t *ev)
{
    select_track((int)(uintptr_t)lv_event_get_user_data(ev), true);
}

static void mute_cb(lv_event_t *ev)
{
    toggle_mute((int)(uintptr_t)lv_event_get_user_data(ev));
}

/* ---- 作る ---- */

static int cell_x(int s)
{
    return CELL_X + s * CELL_PITCH + (s / 4) * CELL_GAP;
}

static void build_mixer(lv_obj_t *scr)
{
    mixer = box(scr, 0, 0, SCREEN_W, SCREEN_H, C_BG, 0);
    lv_obj_set_clickable(mixer, true);
    button(mixer, 16, 12, 56, 52, &lv_font_montserrat_28, LV_SYMBOL_LEFT, KEYS_ESC, NULL);
    label(mixer, &lv_font_montserrat_28, C_TEXT, 94, 20, "Loop   /   MIXER");
    mix_play = button(mixer, 360, 12, 82, 52, &lv_font_montserrat_20, "", KEY_PLAY, NULL);
    mix_mute = button(mixer, 454, 12, 132, 52, &lv_font_montserrat_20, "MUTE", 'M', NULL);
    label(mixer, &lv_font_montserrat_14, C_DIM, 615, 20,
          "z x c v b n m ,   audition      arrows   select      . /   adjust      Backspace   reset FX      M   mute");
    label(mixer, &lv_font_montserrat_14, C_DIM, 615, 42,
          "Filters in Hz     /     Delay in eighth notes     /     MIDI uses volume for velocity");
    label(mixer, &lv_font_montserrat_14, C_DIM, 20, 92, "TRACK");
    for (int r = 0; r < MIX_ROWS; r++)
        mix_labels[r] = label(mixer, &lv_font_montserrat_20, C_DIM, 20, 138 + r * 49, mix_names[r]);
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        int x = 154 + t * 169;
        mix_titles[t] = button(mixer, x, 76, 161, 44, &lv_font_montserrat_20, "", "zxcvbnm,"[t], NULL);
        for (int r = 0; r < MIX_ROWS; r++) {
            int key = KEY_MIX_CELL + 3 * (r * ENGINE_TRACKS + t);
            int y = 126 + r * 49;
            mix_values[r][t] = button(mixer, x + 43, y, 75, 44, &lv_font_montserrat_20, "", key, NULL);
            for (int k = 0; k < 2; k++) {
                lv_obj_t *btn;
                int action = key + k + 1;
                button(mixer, x + k * 120, y, 41, 44, &lv_font_montserrat_14,
                       k ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, action, &btn);
                lv_obj_add_event_cb(btn, button_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(uintptr_t)action);
            }
        }
    }
    lv_obj_t *live = box(mixer, 1522, 12, 382, 452, C_PANEL, 10);
    label(live, &lv_font_montserrat_28, C_TEXT, 22, 18, "LIVE FX");
    label(live, &lv_font_montserrat_14, C_DIM, 22, 56, "Hold a key or pad to affect the mix");
    for (int i = 0; i < FX_PAN; i++) {
        lv_obj_t *pad = box(live, 16, 90 + 71 * i, 350, 62, C_BUTTON, 8);
        lv_obj_set_clickable(pad, true);
        lv_obj_add_event_cb(pad, pad_event, LV_EVENT_ALL, (void *)(uintptr_t)i);
        char text[32];
        snprintf(text, sizeof text, "%c      %s", hold_keys[i], mix_names[2 + i]);
        pads[i] = label(pad, &lv_font_montserrat_20, C_TEXT, 26, 19, text);
    }
    lv_obj_set_hidden(mixer, true);
}

static void build(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    /* 上の帯 */
    button(scr, 16, 12, 60, 56, &lv_font_montserrat_14, "LIVE", '<', NULL);
    bank_lbl = button(scr, 84, 12, 108, 56, &lv_font_montserrat_20, "", 'G', NULL);
    button(scr, 200, 12, 74, 56, &lv_font_montserrat_20, "EDIT", 'X', NULL);
    button(scr, 282, 12, 54, 56, &lv_font_montserrat_20, "FX", '>', NULL);
    play_lbl = button(scr, 344, 12, 62, 56, &lv_font_montserrat_28, LV_SYMBOL_PLAY, KEY_PLAY, NULL);
    button(scr, 414, 12, 56, 56, &lv_font_montserrat_28, LV_SYMBOL_MINUS, KEY_TEMPO_DN, NULL);
    tempo_lbl = label(scr, &lv_font_montserrat_40, C_ON, 470, 16, "");
    lv_obj_set_width(tempo_lbl, 210);
    lv_obj_set_style_text_align(tempo_lbl, LV_TEXT_ALIGN_CENTER, 0);
    button(scr, 680, 12, 56, 56, &lv_font_montserrat_28, LV_SYMBOL_PLUS, KEY_TEMPO_UP, NULL);
    button(scr, 744, 12, 56, 56, &lv_font_montserrat_28, LV_SYMBOL_MINUS, KEY_SWING_DN, NULL);
    swing_lbl = label(scr, &lv_font_montserrat_28, C_TEXT, 800, 24, "");
    lv_obj_set_width(swing_lbl, 214);
    lv_obj_set_style_text_align(swing_lbl, LV_TEXT_ALIGN_CENTER, 0);
    button(scr, 1014, 12, 56, 56, &lv_font_montserrat_28, LV_SYMBOL_PLUS, KEY_SWING_UP, NULL);
    length_lbl = button(scr, 1078, 12, 138, 56, &lv_font_montserrat_20, "", 'B', NULL);
    page_lbl = button(scr, 1224, 12, 122, 56, &lv_font_montserrat_20, "", 'V', NULL);
    button(scr, 1354, 12, 50, 56, &lv_font_montserrat_20, LV_SYMBOL_MINUS, 'D', NULL);
    note_lbl = button(scr, 1412, 12, 114, 56, &lv_font_montserrat_20, "NOTE", 'N', NULL);
    button(scr, 1534, 12, 50, 56, &lv_font_montserrat_20, LV_SYMBOL_PLUS, 'F', NULL);
    lv_obj_t *title = label(scr, &lv_font_montserrat_28, C_TEXT, 1592, 15, "SKJAR-LOOP");
    lv_obj_set_style_text_letter_space(title, -1, 0);
    status_lbl = label(scr, &lv_font_montserrat_12, C_DIM, 1592, 50, STATUS_HINT);
    lv_obj_set_size(status_lbl, 186, 32);
    button(scr, SCREEN_W - 16 - 56 - 64, 12, 56, 56, &lv_font_montserrat_28, "?", KEY_HELP, NULL);
    button(scr, SCREEN_W - 16 - 56, 12, 56, 56, &lv_font_montserrat_28, LV_SYMBOL_CLOSE, KEYS_ESC, NULL);
    lv_label_set_long_mode(status_lbl, LV_LABEL_LONG_MODE_DOTS);

    /* 再生の位置の印 */
    playhead = box(scr, cell_x(0), GRID_Y - 8, CELL_W, 4, C_PLAYHEAD, 2);
    lv_obj_set_hidden(playhead, true);

    /* トラックと格子 */
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        int y = GRID_Y + t * ROW_PITCH;
        track_btn[t] = box(scr, TRACK_X, y, TRACK_W, ROW_H, C_BUTTON, 8);
        lv_obj_set_clickable(track_btn[t], true);
        lv_obj_add_event_cb(track_btn[t], track_cb, LV_EVENT_PRESSED, (void *)(uintptr_t)t);
        char key_hint[4] = { "zxcvbnm,"[t], 0 };
        label(track_btn[t], &lv_font_montserrat_14, C_DIM, 12, 14, key_hint);
        track_lbl[t] = label(track_btn[t], &lv_font_montserrat_20, C_TEXT, 36, 11, "");

        mute_btn[t] = box(scr, MUTE_X, y, MUTE_W, ROW_H, C_BUTTON, 8);
        lv_obj_set_clickable(mute_btn[t], true);
        lv_obj_add_event_cb(mute_btn[t], mute_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)t);
        lv_obj_t *m = label(mute_btn[t], &lv_font_montserrat_20, C_TEXT, 0, 0, "M");
        lv_obj_center(m);

        for (int s = 0; s < ENGINE_BAR; s++) {
            lv_obj_t *c = box(scr, cell_x(s), y, CELL_W, ROW_H, C_CELL, 6);
            lv_obj_set_clickable(c, true);
            void *id = (void *)(uintptr_t)(t * ENGINE_BAR + s);
            lv_obj_add_event_cb(c, cell_cb, LV_EVENT_SHORT_CLICKED, id);
            lv_obj_add_event_cb(c, cell_cb, LV_EVENT_LONG_PRESSED, id);
            cells[t][s] = c;
            lv_obj_set_style_border_color(c, lv_color_hex(C_TEXT), 0);
            note_labels[t][s] = label(c, &lv_font_montserrat_20, C_BG, 0, 0, "");
            lv_obj_center(note_labels[t][s]);
        }
    }

    /* 右：選んだトラック */
    lv_obj_t *p = box(scr, PANEL_X, GRID_Y, PANEL_W, 8 * ROW_PITCH - (ROW_PITCH - ROW_H), C_PANEL, 10);
    button(p, 8, 4, 44, 44, &lv_font_montserrat_20, LV_SYMBOL_LEFT, 'Y', NULL);
    sel_lbl = label(p, &lv_font_montserrat_20, C_TEXT, 64, 14, "");
    button(p, 204, 4, 44, 44, &lv_font_montserrat_20, LV_SYMBOL_RIGHT, 'T', NULL);
    for (int i = 0; i < PANEL_ROWS; i++) {
        lv_obj_t *r = box(p, 8, PROW_Y + i * PROW_PITCH, PANEL_W - 16, PROW_H, C_PANEL, 8);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, button_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)(KEY_ROW_SEL + i));
        prow[i] = r;
        prow_name[i] = label(r, &lv_font_montserrat_14, C_DIM, 8, 14, "");
        prow_value[i] = label(r, &lv_font_montserrat_20, C_TEXT, 82, 11, "");
        button(r, 140, 2, 44, 40, &lv_font_montserrat_20, LV_SYMBOL_MINUS, KEY_ROW_DN + i, NULL);
        button(r, 192, 2, 44, 40, &lv_font_montserrat_20, LV_SYMBOL_PLUS, KEY_ROW_UP + i, NULL);
    }
    int y = PROW_Y + PANEL_ROWS * PROW_PITCH;
    sample_lbl = label(p, &lv_font_montserrat_14, C_DIM, 16, y + 4, "");
    lv_obj_set_width(sample_lbl, PANEL_W - 32);
    lv_label_set_long_mode(sample_lbl, LV_LABEL_LONG_MODE_DOTS);
    button(p, 8, y + 26, 78, 44, &lv_font_montserrat_14, "WAVE", KEYS_TAB, NULL);
    rec_lbl = button(p, 92, y + 26, 60, 44, &lv_font_montserrat_14, "REC", 'R', &rec_btn);
    button(p, 158, y + 26, 42, 44, &lv_font_montserrat_20, LV_SYMBOL_LEFT, 'J', &load_prev_btn);
    button(p, 206, y + 26, 42, 44, &lv_font_montserrat_20, LV_SYMBOL_RIGHT, 'K', &load_next_btn);
    label(p, &lv_font_montserrat_14, C_FAINT, 16, y + 76, "Tab  wave     Enter  row     ?  keys");

    /* Step inspector replaces the sound controls while editing. */
    detail = box(scr, PANEL_X, GRID_Y, PANEL_W, 387, C_PANEL, 10);
    detail_title = label(detail, &lv_font_montserrat_20, C_TEXT, 14, 15, "");
    button(detail, 200, 4, 48, 44, &lv_font_montserrat_20, LV_SYMBOL_LEFT, 'E', NULL);
    for (int i = 0; i < 5; i++) {
        lv_obj_t *r = box(detail, 4, 52 + i * 48, PANEL_W - 8, 44, C_PANEL, 6);
        detail_rows[i] = r;
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, button_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)(KEY_RESET_ROW + i));
        detail_names[i] = label(r, &lv_font_montserrat_14, C_DIM, 6, 14, "");
        values[i] = label(r, &lv_font_montserrat_20, C_TEXT, 82, 10, "");
        for (int j = 0; j < 2; j++) {
            int key = (j ? KEY_DETAIL_UP : KEY_DETAIL_DOWN) + i;
            lv_obj_t *btn;
            button(r, 144 + 52 * j, 0, 46, 44, &lv_font_montserrat_20,
                   j ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, key, &btn);
            lv_obj_add_event_cb(btn, button_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(uintptr_t)key);
        }
    }
    detail_hint = label(detail, &lv_font_montserrat_14, C_DIM, 12, 204, "");
    detail_on = button(detail, 8, 298, 66, 46, &lv_font_montserrat_14, "", KEY_ENABLE, NULL);
    button(detail, 80, 298, 80, 46, &lv_font_montserrat_14, "COPY", 'S', NULL);
    button(detail, 166, 298, 82, 46, &lv_font_montserrat_14, "PASTE", KEY_PASTE_STEP, NULL);
    const char *pages[] = {"STEP", "TIME", "LOCK"};
    for (int i = 0; i < 3; i++)
        tabs[i] = button(detail, 8 + i * 82, 348, 76, 36, &lv_font_montserrat_14, pages[i], KEY_TAB + i, NULL);

    bank = box(scr, CELL_X, GRID_Y, PANEL_X - 16 - CELL_X, 387, C_PANEL, 10);
    label(bank, &lv_font_montserrat_20, C_TEXT, 28, 18, "PATTERNS");
    label(bank, &lv_font_montserrat_14, C_DIM, 205, 22, "q w e r t y u i    /    a s d f g h j k       Switch on next bar       -  empty");
    button(bank, 1264, 6, 54, 44, &lv_font_montserrat_20, LV_SYMBOL_LEFT, 'G', NULL);
    for (int i = 0; i < ENGINE_PATTERNS; i++)
        slots[i] = button(bank, 28 + i % 8 * 161, 62 + i / 8 * 72, 150, 62,
                          &lv_font_montserrat_20, "", pattern_keys[i], NULL);
    label(bank, &lv_font_montserrat_14, C_DIM, 28, 218, "COPY FROM CURRENT SELECTION");
    const char *types[] = {"STEP", "BAR", "TRACK", "PATTERN"};
    for (int i = 0; i < 4; i++)
        button(bank, 28 + i * 161, 248, 150, 58, &lv_font_montserrat_20, types[i], "SHAW"[i], NULL);
    paste_lbl = button(bank, 682, 248, 280, 58, &lv_font_montserrat_20, "", 'I', NULL);
    button(bank, 992, 248, 150, 58, &lv_font_montserrat_20, "UNDO", 'Z', NULL);
    button(bank, 1153, 248, 150, 58, &lv_font_montserrat_20, "REDO", 'U', NULL);
    label(bank, &lv_font_montserrat_14, C_DIM, 28, 336,
          "Shift + S / H / A / W   copy      Shift + I   paste      Shift + Z / U   undo / redo      Shift + G   close");
    lv_obj_set_hidden(bank, true);

    tools = box(scr, CELL_X, GRID_Y, PANEL_X - 16 - CELL_X, 387, C_PANEL, 10);
    label(tools, &lv_font_montserrat_20, C_TEXT, 28, 20, "EDIT RANGE");
    label(tools, &lv_font_montserrat_14, C_DIM, 210, 24, "Choose track and steps. Shift wraps notes. Random changes triggers only.");
    button(tools, 1264, 6, 54, 44, &lv_font_montserrat_20, LV_SYMBOL_LEFT, 'X', NULL);
    scope_lbl = button(tools, 28, 78, 280, 60, &lv_font_montserrat_20, "", 'a', NULL);
    button(tools, 28, 154, 280, 60, &lv_font_montserrat_20, "THIS BAR", 'b', NULL);
    button(tools, 28, 230, 280, 60, &lv_font_montserrat_20, "FULL PATTERN", 'p', NULL);
    const char *titles[] = {"FROM", "TO", "DENSITY"};
    for (int i = 0; i < 3; i++) {
        int y = 78 + i * 76;
        label(tools, &lv_font_montserrat_20, C_DIM, 372, y + 18, titles[i]);
        range_values[i] = label(tools, &lv_font_montserrat_28, C_TEXT, 606, y + 13, "");
        for (int j = 0; j < 2; j++) {
            int key = (j ? KEY_RANGE_UP : KEY_RANGE_DN) + i;
            lv_obj_t *btn;
            button(tools, 510 + j * 208, y, 68, 60, &lv_font_montserrat_20, j ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, key, &btn);
            lv_obj_add_event_cb(btn, button_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(uintptr_t)key);
        }
    }
    button(tools, 866, 78, 440, 60, &lv_font_montserrat_20, LV_SYMBOL_LEFT "   SHIFT LEFT", 'q', NULL);
    button(tools, 866, 154, 440, 60, &lv_font_montserrat_20, "SHIFT RIGHT   " LV_SYMBOL_RIGHT, 'w', NULL);
    button(tools, 866, 230, 440, 60, &lv_font_montserrat_20, "RANDOMIZE", 'r', NULL);
    label(tools, &lv_font_montserrat_14, C_DIM, 28, 336,
          "a  track / all       b  bar       p  pattern       Enter  field       . /  value       q w  shift       r  randomize       Esc  close");
    lv_obj_set_hidden(tools, true);

    /* キーの説明（? で出す。格子の上に重ねる。タッチでも消える） */
    help_box = box(scr, CELL_X, GRID_Y, PANEL_X - 16 - CELL_X, 8 * ROW_PITCH - (ROW_PITCH - ROW_H), C_PANEL, 10);
    lv_obj_set_style_border_color(help_box, lv_color_hex(C_FAINT), 0);
    lv_obj_set_style_border_width(help_box, 2, 0);
    lv_obj_set_clickable(help_box, true);
    lv_obj_add_event_cb(help_box, button_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)KEY_HELP);
    static const char *const help[][2] = {
        { "PLAY", NULL },
        { "q w e r t y u i", "steps 1-8" },
        { "a s d f g h j k", "steps 9-16" },
        { "z x c v b n m ,", "select + play a track" },
        { "Up  Down", "select a track" },
        { "Space", "play / stop" },
        { "M   C", "mute / clear the steps" },
        { "B   V", "length / edit bar" },
        { "SOUND", NULL },
        { "Enter", "next row (volume, sound)" },
        { ".   /", "row value  -  +" },
        { "o p   O P", "tempo  -1 +1  /  -10 +10" },
        { "l   L", "swing  -1  +1" },
        { "T   Y", "next / previous sound" },
        { "R   J K", "record / browse WAV" },
        { "N   D F", "note mode / pitch - +" },
    };
    const int nhelp = (int)(sizeof help / sizeof help[0]);
    for (int i = 0, col = 0, row = 0; i < nhelp; i++, row++) {
        if (i > 0 && help[i][1] == NULL) {
            col++;
            row = 0;
        }
        int x = 40 + col * 640;
        int y = 24 + row * 42;
        if (help[i][1] == NULL) {
            label(help_box, &lv_font_montserrat_14, C_DIM, x, y + 6, help[i][0]);
        } else {
            label(help_box, &lv_font_montserrat_20, C_ON, x, y, help[i][0]);
            label(help_box, &lv_font_montserrat_20, C_TEXT, x + 220, y, help[i][1]);
        }
    }
    label(help_box, &lv_font_montserrat_14, C_DIM, 40, 350, "Shift + .  FX     Tab  wave     G  patterns     X  edit range     E  step details     N  detail tab     C  reset time / toggle lock     Z / U  undo / redo     Esc  close");
    lv_obj_set_hidden(help_box, true);

    wave_panel = box(scr, 0, 0, SCREEN_W, SCREEN_H, C_BG, 0);
    lv_obj_set_clickable(wave_panel, true);
    button(wave_panel, 16, 12, 56, 52, &lv_font_montserrat_28, LV_SYMBOL_LEFT, KEYS_ESC, NULL);
    label(wave_panel, &lv_font_montserrat_28, C_TEXT, 90, 21, "WAVE");
    wave_info = label(wave_panel, &lv_font_montserrat_20, C_DIM, 208, 26, "");
    lv_obj_set_width(wave_info, 554);
    lv_label_set_long_mode(wave_info, LV_LABEL_LONG_MODE_DOTS);
    button(wave_panel, 780, 12, 54, 52, &lv_font_montserrat_20, LV_SYMBOL_LEFT, 'J', NULL);
    button(wave_panel, 842, 12, 54, 52, &lv_font_montserrat_20, LV_SYMBOL_RIGHT, 'K', NULL);
    wave_transport = button(wave_panel, 918, 12, 110, 52, &lv_font_montserrat_20, "PLAY", ' ', NULL);
    wave_choke = button(wave_panel, 1040, 12, 176, 52, &lv_font_montserrat_20, "", 'c', NULL);
    for (int i = 0; i < 3; i++)
        wave_buttons[i] = button(wave_panel, 1240 + 166 * i, 12, 158, 52, &lv_font_montserrat_20, "", "Rbd"[i], NULL);
    button(wave_panel, 1740, 12, 164, 52, &lv_font_montserrat_20, "MAP x8", 'a', NULL);
    wave_plot = box(wave_panel, 16, 78, WAVE_WIDTH, WAVE_HEIGHT, C_PANEL, 6);
    wave_empty = label(wave_plot, &lv_font_montserrat_20, C_DIM, 0, 0, "");
    lv_obj_center(wave_empty);
    lv_obj_set_clickable(wave_plot, true);
    lv_obj_add_event_cb(wave_plot, draw_wave, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(wave_plot, drag_wave, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(wave_plot, drag_wave, LV_EVENT_PRESSING, NULL);
    for (int i = 0; i < ENGINE_TRACKS; i++) {
        char title[32];
        snprintf(title, sizeof title, "%c    SLICE %d", "qwertyui"[i], i + 1);
        wave_pads[i] = button(wave_panel, 16 + 237 * i, 262, 229, 62, &lv_font_montserrat_20, title, "qwertyui"[i], NULL);
    }
    wave_in = button(wave_panel, 16, 342, 218, 54, &lv_font_montserrat_20, "", 'v', NULL);
    wave_out = button(wave_panel, 244, 342, 218, 54, &lv_font_montserrat_20, "", 'n', NULL);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *btn;
        int key = i ? '/' : '.';
        button(wave_panel, 472 + 108 * i, 342, 98, 54, &lv_font_montserrat_20, i ? "+1 ms" : "-1 ms", key, &btn);
        lv_obj_add_event_cb(btn, button_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(uintptr_t)key);
    }
    button(wave_panel, 690, 342, 150, 54, &lv_font_montserrat_20, "RESET", 'f', NULL);
    button(wave_panel, 852, 342, 188, 54, &lv_font_montserrat_20, "PLAY TRIM", 'p', NULL);
    wave_step = button(wave_panel, 1052, 342, 292, 54, &lv_font_montserrat_20, "", 's', NULL);
    button(wave_panel, 1740, 342, 164, 54, &lv_font_montserrat_20, "CONFIRM", KEYS_ENTER, &wave_ok);
    wave_hint = label(wave_panel, &lv_font_montserrat_20, C_ON, 20, 410, "");
    lv_obj_set_width(wave_hint, 1870);
    lv_label_set_long_mode(wave_hint, LV_LABEL_LONG_MODE_DOTS);
    label(wave_panel, &lv_font_montserrat_14, C_DIM, 20, 448,
          "v n  in / out      . /  1 ms      arrows  1 frame      f  reset      p  play trim      s  set step      c  choke      R  mic      b  mix      d  mic x8      a  map x8      Space  sequencer      Tab  close");
    lv_obj_set_hidden(wave_panel, true);
    build_mixer(scr);
    build_live(scr);

}

/* ---- 外から ---- */

void loop_view_create(lv_obj_t *screen, engine_t *e, const loop_options_t *o, void (*quit)(void))
{
    eng = e;
    opt = *o;
    base_file = opt.project_file;
    quit_cb = quit;

    if (opt.project_file && project_load(opt.project_file, eng, paths)) {
        for (int t = 0; t < ENGINE_TRACKS; t++)
            if (paths[t][0] && !load_sample(t, paths[t], true))
                fprintf(stderr, "cannot read the sample %s\n", paths[t]);
    } else {
        engine_default_pattern(eng);
    }
    for (int t = 0; t < ENGINE_TRACKS; t++)
        seen_triggers[t] = eng->tracks[t].triggers;

    build(screen);
    show_all();

    keys_source_open(lv_obj_get_display(screen), loop_view_key);
    keys_source_set_extended(true);
    keys_source_enable(true);
}

void loop_view_leds(uint32_t now, uint8_t rgb[42][3])
{
    loop_led_state_t state = {
        .view = LED_GRID, .track = sel, .bar = page, .slice = wave_slice,
        .recording = armed || recording,
    };
    if (!lv_obj_is_hidden(live_page))
        state.view = song_tab ? LED_SONG : LED_KEYS;
    else if (!lv_obj_is_hidden(mixer))
        state.view = LED_MIXER;
    else if (!lv_obj_is_hidden(wave_panel))
        state.view = LED_WAVE;
    else if (!lv_obj_is_hidden(tools) || !lv_obj_is_hidden(help_box))
        state.view = LED_OFF;
    else if (!lv_obj_is_hidden(bank))
        state.view = LED_BANK;
    audio_lock();
    loop_led_frame(eng, state, now, rgb);
    audio_unlock();
}

void loop_view_step(uint32_t dt_ms)
{
    keys_source_poll();
    poll_input();
    if (!lv_obj_is_hidden(live_page)) {
        if (!song_tab)
            live_holds();
        audio_lock();
        bool update = live_playing != eng->playing || live_step != eng->step || live_pos != eng->chain_pos;
        audio_unlock();
        if (update)
            live_position();
    }
    if (!lv_obj_is_hidden(mixer))
        hold_effects(touch_mask | keys_source_held(hold_keys));
    record_step(dt_ms);

    /* 再生の位置 */
    audio_lock();
    int current = eng->current;
    bool playing = eng->playing;
    int tempo = eng->tempo;
    int step = playing && current == eng->selected ? eng->step : -1;
    audio_unlock();
    if (current != last_current)
        show_bank();
    static bool last_playing;
    static int last_tempo;
    if (last_playing != playing || last_tempo != tempo) {
        if (last_playing != playing)
            show_bank();
        last_playing = playing;
        last_tempo = tempo;
        show_transport();
        if (!lv_obj_is_hidden(mixer))
            show_mixer();
    }
    if (step != shown_step) {
        shown_step = step;
        if (step < 0 || step / ENGINE_BAR != page) {
            lv_obj_set_hidden(playhead, true);
        } else {
            lv_obj_set_x(playhead, cell_x(step % ENGINE_BAR));
            lv_obj_set_hidden(playhead, false);
        }
    }

    /* 鳴ったトラックの名前を光らせる */
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        uint32_t n = eng->tracks[t].triggers;
        bool audible = !eng->tracks[t].mute && (eng->tracks[t].sound != SAMPLER || eng->tracks[t].sample.data);
        if (n != seen_triggers[t]) {
            seen_triggers[t] = n;
            if (audible) {
                bool was = flash_left[t] != 0;
                flash_left[t] = FLASH_MS;
                if (!was)
                    show_track_name(t);
            }
        } else if (flash_left[t]) {
            flash_left[t] = flash_left[t] > dt_ms ? flash_left[t] - dt_ms : 0;
            if (!flash_left[t])
                show_track_name(t);
        }
    }

    if (status_left && !recording) {
        status_left = status_left > dt_ms ? status_left - dt_ms : 0;
        if (!status_left)
            lv_label_set_text(status_lbl, STATUS_HINT);
    }
    if (audio_failed()) {
        static bool told;
        if (!told) {
            told = true;
            loop_view_set_status("No sound output (aplay stopped)");
            status_left = UINT32_MAX;
        }
    }

    if (dirty && opt.project_file && !recording) {
        save_left = save_left > dt_ms ? save_left - dt_ms : 0;
        if (!save_left)
            loop_view_save();
    }
}

void loop_view_save(void)
{
    if (recording)
        stop_recording();
    if (!opt.project_file || !dirty)
        return;
    if (!save_copy(opt.project_file)) {
        fprintf(stderr, "cannot save %s\n", opt.project_file);
        save_left = SAVE_DELAY_MS;
        return;
    }
    dirty = false;
}
