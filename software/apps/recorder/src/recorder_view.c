/*
 * skjar-recorder の画面。1920 × 480 の横長。
 *   左：今の時間（録音中は録った長さ、再生中は再生した位置）、状態、波形、音の大きさのメーター、ボタン
 *   右：録音の一覧（新しい順）とキーの説明
 *
 * 波形：録音中は、50 ms ごとの振れ幅の最大を 1 本の棒にして、右から流す（最後の約 9 秒）。
 *       録音していないときは、選んだ録音の全体の概略（wav_overview）。再生中は、再生した所まで明るくする。
 *       高さは dBFS（−60〜0 dB）で決める（小さい音も見えるように）。
 *
 * キー：Space か R で録音を始める・止める。Enter か P で選んだ録音を鳴らす・止める。↑ ↓（← → も）で選ぶ。
 *       Backspace か D を 2 回（3 秒以内）で消す。G でマイクのゲイン（0・+12・+24・+36 dB）。Esc で終わる。
 */
#include "recorder_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "clips.h"
#include "keys_source.h"
#include "level.h"
#include "mic.h"
#include "platform.h"
#include "wav.h"

#define SCREEN_W    1920
#define SCREEN_H    480

#define WAVE_X      100
#define WAVE_Y      150
#define WAVE_W      1100
#define WAVE_H      180
#define BAR_PITCH   6
#define BAR_W       4
#define NBARS       (WAVE_W / BAR_PITCH)
#define BAR_SAMPLES (MIC_RATE / 20)         /* 1 本の棒 = 50 ms */
#define DB_FLOOR    (-60.0)

#define LIST_X      1290
#define LIST_W      610
#define LIST_ROWS_MAX 200                   /* 一覧に並べる数の上限（古いものは出さない） */

#define DELETE_CONFIRM_MS 3000
#define STATUS_MS   4000

#define COLOR_BG        lv_color_hex(0x111418)
#define COLOR_PANEL     lv_color_hex(0x1A1F26)
#define COLOR_BUTTON    lv_color_hex(0x2A313B)
#define COLOR_SELECTED  lv_color_hex(0x34404F)
#define COLOR_RED       lv_color_hex(0xE5484D)
#define COLOR_GREEN     lv_color_hex(0x46A758)
#define COLOR_YELLOW    lv_color_hex(0xF5D90A)
#define COLOR_BLUE      lv_color_hex(0x4C9AFF)
#define COLOR_DIM       lv_color_hex(0x8B949E)
#define COLOR_FAINT     lv_color_hex(0x3A424D)

static recorder_options_t opt;
static void (*quit_cb)(void);

/* ---- 状態 ---- */

static clip_t clips[CLIPS_MAX];
static int nclips;
static int sel = -1;                    /* 選んだ録音（clips の番号）。なければ −1 */
static uint16_t sel_bars[NBARS];        /* 選んだ録音の波形の概略 */
static bool sel_bars_ok;

static bool recording;
static wav_writer_t writer;
static level_t level;
static int gain_db = LEVEL_GAIN_DEFAULT;
static char rec_name[CLIPS_NAME_MAX];
static uint16_t rec_bars[NBARS];        /* 録音中の棒（リング。rec_head が次に書く所） */
static int rec_head;
static int bar_peak;
static int bar_count;
static double meter_db = -120.0;
static uint32_t last_read_ms;

static bool playing;
static uint32_t play_start_ms;
static long play_len_ms;

static uint32_t delete_until;           /* この時刻までにもう一度押せば消す */
static uint32_t status_until;

/* ---- 部品 ---- */

static lv_obj_t *lbl_time, *lbl_state, *lbl_status, *lbl_empty;
static lv_obj_t *wave, *meter;
static lv_obj_t *lbl_rec, *lbl_play, *lbl_delete, *lbl_gain;
static lv_obj_t *list, *lbl_count;
static lv_obj_t *rows[LIST_ROWS_MAX];
static int nrows;

static void refresh_labels(void);
static void select_clip(int index);

/* 同じ文字なら書かない（10 ms ごとに書き直すと、そのたびに描き直しになる） */
static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0)
        lv_label_set_text(label, text);
}

static void show_status(const char *text, lv_color_t color)
{
    lv_label_set_text(lbl_status, text);
    lv_obj_set_style_text_color(lbl_status, color, 0);
    status_until = lv_tick_get() + STATUS_MS;
}

/* ---- 設定（ゲイン） ---- */

static void load_conf(void)
{
    if (!opt.conf_path)
        return;
    FILE *f = fopen(opt.conf_path, "r");
    if (!f)
        return;
    char line[128];
    while (fgets(line, sizeof line, f))
        if (strncmp(line, "gain=", 5) == 0)
            gain_db = atoi(line + 5);
    fclose(f);
}

static void save_conf(void)
{
    if (!opt.conf_path)
        return;
    FILE *f = fopen(opt.conf_path, "w");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", opt.conf_path);
        return;
    }
    fprintf(f, "gain=%d\n", gain_db);
    fclose(f);
}

/* ---- 一覧 ---- */

static void row_clicked(lv_event_t *e)
{
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    if (recording)
        return;
    select_clip(index);
}

static lv_obj_t *row_label(lv_obj_t *row, const lv_font_t *font, lv_color_t color, lv_align_t align, int x)
{
    lv_obj_t *l = lv_label_create(row);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_align(l, align, x, 0);
    return l;
}

static void rebuild_list(void)
{
    lv_obj_clean(list);
    nrows = nclips < LIST_ROWS_MAX ? nclips : LIST_ROWS_MAX;
    for (int i = 0; i < nrows; i++) {
        lv_obj_t *row = lv_button_create(list);
        lv_obj_set_size(row, lv_pct(100), 54);
        lv_obj_set_style_bg_color(row, COLOR_PANEL, 0);
        lv_obj_set_style_bg_color(row, COLOR_SELECTED, LV_STATE_CHECKED);
        lv_obj_set_style_border_color(row, COLOR_RED, LV_STATE_CHECKED);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_border_width(row, 5, LV_STATE_CHECKED);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_hor(row, 16, 0);
        lv_obj_add_event_cb(row, row_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        char text[CLIPS_NAME_MAX + 16];
        clips_title(clips[i].name, text, sizeof text);
        lv_obj_t *t = row_label(row, &lv_font_montserrat_20, lv_color_white(), LV_ALIGN_LEFT_MID, 0);
        lv_obj_set_width(t, LIST_W - 180);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(t, text);
        clips_format_time(clips[i].duration_ms, false, text, sizeof text);
        lv_label_set_text(row_label(row, &lv_font_montserrat_20, COLOR_DIM, LV_ALIGN_RIGHT_MID, 0), text);
        rows[i] = row;
    }
    char text[64];
    if (nclips > nrows)
        snprintf(text, sizeof text, "%d recordings (newest %d shown)", nclips, nrows);
    else
        snprintf(text, sizeof text, nclips == 1 ? "%d recording" : "%d recordings", nclips);
    lv_label_set_text(lbl_count, text);
}

static void select_clip(int index)
{
    if (index >= nrows)
        index = nrows - 1;
    if (index < 0)
        index = nrows > 0 ? 0 : -1;
    if (sel >= 0 && sel < nrows)
        lv_obj_remove_state(rows[sel], LV_STATE_CHECKED);
    if (index != sel && playing) {
        platform_audio_stop();
        playing = false;
    }
    sel = index;
    sel_bars_ok = false;
    delete_until = 0;
    if (sel >= 0) {
        lv_obj_add_state(rows[sel], LV_STATE_CHECKED);
        lv_obj_scroll_to_view(rows[sel], LV_ANIM_OFF);
        char path[800];
        clips_path(opt.dir, clips[sel].name, path, sizeof path);
        sel_bars_ok = wav_overview(path, NBARS, sel_bars);
    }
    lv_obj_invalidate(wave);
    refresh_labels();
}

/* 一覧を読み直して、名前が name のもの（NULL なら前と同じ番号）を選ぶ */
static void reload(const char *name)
{
    char keep[CLIPS_NAME_MAX] = "";
    if (name)
        snprintf(keep, sizeof keep, "%s", name);
    int old = sel;
    sel = -1;
    nclips = clips_list(opt.dir, clips, CLIPS_MAX);
    rebuild_list();
    int pick = old;
    if (keep[0])
        for (int i = 0; i < nrows; i++)
            if (strcmp(clips[i].name, keep) == 0)
                pick = i;
    select_clip(pick);
}

/* ---- 録音 ---- */

static void stop_playback(void)
{
    if (playing) {
        platform_audio_stop();
        playing = false;
    }
}

void recorder_view_start(void)
{
    if (recording)
        return;
    stop_playback();
    if (!clips_make_dir(opt.dir)) {
        char text[700];
        snprintf(text, sizeof text, "Cannot create %s", opt.dir);
        show_status(text, COLOR_RED);
        return;
    }
    if (!clips_new_name(opt.dir, time(NULL), rec_name, sizeof rec_name)) {
        show_status("Cannot make a file name", COLOR_RED);
        return;
    }
    char path[800];
    clips_path(opt.dir, rec_name, path, sizeof path);
    if (!wav_open(&writer, path, MIC_RATE)) {
        char text[900];
        snprintf(text, sizeof text, "Cannot write %s", path);
        show_status(text, COLOR_RED);
        return;
    }
    if (opt.tone_hz > 0) {
        mic_open_tone(opt.tone_hz);
    } else if (!mic_open(opt.mic_device)) {
        wav_close(&writer);
        remove(path);
        show_status("Cannot open the microphone", COLOR_RED);
        return;
    }
    level_init(&level, gain_db);
    memset(rec_bars, 0, sizeof rec_bars);
    rec_head = 0;
    bar_peak = 0;
    bar_count = 0;
    meter_db = -120.0;
    last_read_ms = lv_tick_get();
    recording = true;
    delete_until = 0;
    lv_label_set_text(lbl_status, "");
    lv_obj_invalidate(wave);
    refresh_labels();
}

static void stop_recording(const char *why)
{
    if (!recording)
        return;
    mic_close();
    recording = false;
    uint32_t samples = writer.samples;
    bool ok = wav_close(&writer);
    meter_db = -120.0;
    char text[300];
    if (ok && samples == 0) {
        /* 何も録れなかった（マイクが開けなかったなど）。空のファイルは残さない */
        clips_delete(opt.dir, rec_name);
        show_status(why ? why : "Nothing was recorded", COLOR_RED);
        reload(NULL);
        return;
    }
    if (!ok) {
        snprintf(text, sizeof text, "Could not finish %s (disk full?)", rec_name);
        show_status(text, COLOR_RED);
    } else if (why) {
        show_status(why, COLOR_RED);
    } else {
        char len[32];
        clips_format_time((long)((uint64_t)samples * 1000 / MIC_RATE), true, len, sizeof len);
        snprintf(text, sizeof text, "Saved %s (%s)", rec_name, len);
        show_status(text, COLOR_GREEN);
    }
    reload(rec_name);
}

bool recorder_view_is_recording(void)
{
    return recording;
}

uint32_t recorder_view_recording_ms(void)
{
    return recording ? (uint32_t)((uint64_t)writer.samples * 1000 / MIC_RATE) : 0;
}

void recorder_view_shutdown(void)
{
    stop_recording(NULL);
    stop_playback();
}

static void read_mic(void)
{
    static int16_t buf[4800];
    uint32_t now = lv_tick_get();
    uint32_t elapsed = now - last_read_ms;
    last_read_ms = now;
    int chunk_peak = 0;
    bool any = false;
    for (int round = 0; round < 8; round++) {
        int n = mic_read(buf, (int)(sizeof buf / sizeof buf[0]), elapsed);
        elapsed = 0;                        /* 作る音は、1 回目で経った時間の分を全部作る */
        if (n < 0) {
            stop_recording("The microphone stopped (saved what was recorded)");
            return;
        }
        if (n == 0)
            break;
        any = true;
        int peak = level_process(&level, buf, n);
        if (peak > chunk_peak)
            chunk_peak = peak;
        if (!wav_write(&writer, buf, n)) {
            stop_recording("Write failed (disk full?)");
            return;
        }
        /* 50 ms ごとに棒を 1 本 */
        for (int i = 0; i < n; i++) {
            int v = buf[i] < 0 ? -buf[i] : buf[i];
            if (v > bar_peak)
                bar_peak = v;
            if (++bar_count >= BAR_SAMPLES) {
                rec_bars[rec_head] = (uint16_t)bar_peak;
                rec_head = (rec_head + 1) % NBARS;
                bar_peak = 0;
                bar_count = 0;
                lv_obj_invalidate(wave);
            }
        }
    }
    /* メーター：上がるときはすぐ、下がるときはゆっくり（10 ms ごとに 0.6 dB） */
    double db = any ? level_dbfs(chunk_peak) : -120.0;
    if (db > meter_db)
        meter_db = db;
    else
        meter_db = meter_db - 0.6 < db ? db : meter_db - 0.6;
}

/* ---- 再生 ---- */

static void toggle_play(void)
{
    if (recording)
        return;
    if (playing) {
        stop_playback();
        refresh_labels();
        lv_obj_invalidate(wave);
        return;
    }
    if (sel < 0)
        return;
    char path[800];
    clips_path(opt.dir, clips[sel].name, path, sizeof path);
    platform_audio_play(path);
    playing = true;
    play_start_ms = lv_tick_get();
    play_len_ms = clips[sel].duration_ms > 0 ? clips[sel].duration_ms : 0;
    refresh_labels();
}

static long play_pos_ms(void)
{
    long pos = (long)(lv_tick_get() - play_start_ms);
    return pos > play_len_ms ? play_len_ms : pos;
}

/* ---- 消す ---- */

static void delete_selected(void)
{
    if (recording || sel < 0)
        return;
    uint32_t now = lv_tick_get();
    if (!delete_until || (int32_t)(now - delete_until) > 0) {
        delete_until = now + DELETE_CONFIRM_MS;
        char title[CLIPS_NAME_MAX + 16], text[200];
        clips_title(clips[sel].name, title, sizeof title);
        snprintf(text, sizeof text, "Press Delete (Backspace) again to delete %s", title);
        show_status(text, COLOR_YELLOW);
        refresh_labels();
        return;
    }
    delete_until = 0;
    stop_playback();
    char name[CLIPS_NAME_MAX], text[200];
    snprintf(name, sizeof name, "%s", clips[sel].name);
    if (clips_delete(opt.dir, name)) {
        snprintf(text, sizeof text, "Deleted %s", name);
        show_status(text, COLOR_DIM);
    } else {
        snprintf(text, sizeof text, "Cannot delete %s", name);
        show_status(text, COLOR_RED);
    }
    reload(NULL);
}

/* ---- ゲイン ---- */

static void next_gain(void)
{
    gain_db = level_next_gain(gain_db);
    level_set_gain(&level, gain_db);        /* 録音中でも、すぐに効く */
    save_conf();
    refresh_labels();
}

/* ---- 表示 ---- */

static void refresh_labels(void)
{
    char text[64];
    long ms;
    if (recording)
        ms = (long)recorder_view_recording_ms();
    else if (playing)
        ms = play_pos_ms();
    else
        ms = sel >= 0 ? clips[sel].duration_ms : 0;
    clips_format_time(ms < 0 ? 0 : ms, true, text, sizeof text);
    set_text(lbl_time, text);

    static int last_state = -1;
    int st = recording ? ((lv_tick_get() / 500) % 2 ? 1 : 2) : playing ? 3 : 0;
    if (st != last_state) {
        static const char *const names[] = { "Ready", "REC", "", LV_SYMBOL_PLAY "  Playing" };
        lv_label_set_text(lbl_state, names[st]);
        lv_obj_set_style_text_color(lbl_state, st == 3 ? COLOR_BLUE : st ? COLOR_RED : COLOR_DIM, 0);
        last_state = st;
    }

    set_text(lbl_rec, recording ? LV_SYMBOL_STOP "  Stop" : "Record");
    set_text(lbl_play, playing ? LV_SYMBOL_STOP "  Stop" : LV_SYMBOL_PLAY "  Play");
    bool confirm = delete_until && (int32_t)(lv_tick_get() - delete_until) <= 0;
    set_text(lbl_delete, confirm ? "Delete?" : LV_SYMBOL_TRASH "  Delete");
    if (gain_db == 0)
        snprintf(text, sizeof text, "Mic gain 0 dB");
    else
        snprintf(text, sizeof text, "Mic gain %+d dB", gain_db);
    set_text(lbl_gain, text);

    int v = (int)((meter_db - DB_FLOOR) * 100.0 / -DB_FLOOR);
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    static int last_v = -1, last_zone = -1;
    int zone = meter_db > -3.0 ? 2 : meter_db > -12.0 ? 1 : 0;
    if (v != last_v)
        lv_bar_set_value(meter, v, LV_ANIM_OFF);
    if (zone != last_zone)
        lv_obj_set_style_bg_color(meter, zone == 2 ? COLOR_RED : zone == 1 ? COLOR_YELLOW : COLOR_GREEN,
                                  LV_PART_INDICATOR);
    last_v = v;
    last_zone = zone;

    bool empty = !recording && nclips == 0;
    if (empty == lv_obj_is_hidden(lbl_empty))
        lv_obj_set_hidden(lbl_empty, !empty);
}

static int bar_height(int peak)
{
    double f = (level_dbfs(peak) - DB_FLOOR) / -DB_FLOOR;
    f = f < 0.0 ? 0.0 : f > 1.0 ? 1.0 : f;
    int h = (int)(f * WAVE_H);
    return h < 2 ? 2 : h;
}

static void wave_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box;
    lv_obj_get_coords(wave, &box);
    const int mid = box.y1 + WAVE_H / 2;

    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = 1;

    /* 真ん中の線 */
    d.bg_color = COLOR_FAINT;
    lv_area_t a = { box.x1, mid, box.x2, mid };
    lv_draw_rect(layer, &d, &a);

    const uint16_t *bars = NULL;
    int played = -1;
    if (recording) {
        d.bg_color = COLOR_RED;
    } else if (sel >= 0 && sel_bars_ok) {
        bars = sel_bars;
        d.bg_color = playing ? COLOR_DIM : COLOR_BLUE;
        if (playing && play_len_ms > 0)
            played = (int)((int64_t)NBARS * play_pos_ms() / play_len_ms);
    } else {
        return;
    }
    for (int i = 0; i < NBARS; i++) {
        int peak = recording ? rec_bars[(rec_head + i) % NBARS] : bars[i];
        if (recording && peak == 0)
            continue;                       /* まだ録っていない所 */
        int h = bar_height(peak);
        lv_area_t r = { box.x1 + i * BAR_PITCH, mid - h / 2, box.x1 + i * BAR_PITCH + BAR_W - 1, mid + h / 2 };
        lv_color_t keep = d.bg_color;
        if (played >= 0 && i < played)
            d.bg_color = COLOR_BLUE;
        lv_draw_rect(layer, &d, &r);
        d.bg_color = keep;
    }
    if (played >= 0) {
        d.bg_color = lv_color_white();
        int x = box.x1 + (played < NBARS ? played : NBARS - 1) * BAR_PITCH;
        lv_area_t p = { x, box.y1, x + 1, box.y2 };
        lv_draw_rect(layer, &d, &p);
    }
}

/* ---- キー ---- */

static void on_key(uint32_t key)
{
    switch (key) {
    case ' ':
    case 'r':
    case 'R':
        if (recording)
            stop_recording(NULL);
        else
            recorder_view_start();
        break;
    case KEYS_ENTER:
    case 'p':
    case 'P':
        toggle_play();
        break;
    case KEYS_UP:
    case KEYS_LEFT:
        if (!recording && sel > 0)
            select_clip(sel - 1);
        break;
    case KEYS_DOWN:
    case KEYS_RIGHT:
        if (!recording && sel + 1 < nrows)
            select_clip(sel + 1);
        break;
    case KEYS_BACKSPACE:
    case 'd':
    case 'D':
        delete_selected();
        break;
    case 'g':
    case 'G':
        next_gain();
        break;
    case KEYS_ESC:
        recorder_view_shutdown();
        if (quit_cb)
            quit_cb();
        break;
    default:
        break;
    }
}

static void button_cb(lv_event_t *e)
{
    on_key((uint32_t)(uintptr_t)lv_event_get_user_data(e));
}

void recorder_view_poll(void)
{
    keys_source_poll();
    if (recording)
        read_mic();
    if (playing && play_pos_ms() >= play_len_ms && (long)(lv_tick_get() - play_start_ms) > play_len_ms + 300) {
        playing = false;                    /* 鳴り終わった（長さからの見積もり） */
        lv_obj_invalidate(wave);
    }
    if (playing)
        lv_obj_invalidate(wave);
    uint32_t now = lv_tick_get();
    if (status_until && (int32_t)(now - status_until) > 0) {
        status_until = 0;
        lv_label_set_text(lbl_status, "");
    }
    if (delete_until && (int32_t)(now - delete_until) > 0)
        delete_until = 0;
    refresh_labels();
}

/* ---- 作る ---- */

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, int x, int y, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, text);
    return l;
}

static lv_obj_t *make_button(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t color, uint32_t key,
                             lv_obj_t **btn_out)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, color, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)key);
    lv_obj_t *label = lv_label_create(btn);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
    if (btn_out)
        *btn_out = btn;
    return label;
}

void recorder_view_create(lv_obj_t *screen, const recorder_options_t *o, void (*quit)(void))
{
    opt = *o;
    quit_cb = quit;
    load_conf();
    level_init(&level, gain_db);
    gain_db = level.gain_db;

    lv_obj_set_style_bg_color(screen, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(screen, false);

    /* 左上：終わるボタンと題 */
    lv_obj_t *x_label = make_button(screen, 16, 16, 60, 60, COLOR_BUTTON, KEYS_ESC, NULL);
    lv_label_set_text(x_label, LV_SYMBOL_CLOSE);
    make_label(screen, &lv_font_montserrat_28, lv_color_white(), WAVE_X, 28, "SKJAR Recorder");

    lbl_time = make_label(screen, &lv_font_montserrat_40, lv_color_white(), WAVE_X, 84, "0:00.0");
    lbl_state = make_label(screen, &lv_font_montserrat_28, COLOR_DIM, WAVE_X + 230, 94, "Ready");
    lbl_status = make_label(screen, &lv_font_montserrat_20, COLOR_DIM, WAVE_X + 460, 100, "");
    lv_obj_set_width(lbl_status, WAVE_W - 460);
    lv_label_set_long_mode(lbl_status, LV_LABEL_LONG_MODE_DOTS);

    /* 波形 */
    wave = lv_obj_create(screen);
    lv_obj_remove_style_all(wave);
    lv_obj_set_pos(wave, WAVE_X, WAVE_Y);
    lv_obj_set_size(wave, WAVE_W, WAVE_H);
    lv_obj_set_clickable(wave, false);
    lv_obj_add_event_cb(wave, wave_draw, LV_EVENT_DRAW_MAIN, NULL);
    lbl_empty = make_label(wave, &lv_font_montserrat_20, COLOR_DIM, 0, 0, "No recordings yet. Press Space to record.");
    lv_obj_center(lbl_empty);

    /* 音の大きさ（−60〜0 dBFS） */
    meter = lv_bar_create(screen);
    lv_obj_set_pos(meter, WAVE_X, WAVE_Y + WAVE_H + 16);
    lv_obj_set_size(meter, WAVE_W, 14);
    lv_bar_set_range(meter, 0, 100);
    lv_obj_set_style_bg_color(meter, COLOR_FAINT, LV_PART_MAIN);
    lv_obj_set_style_radius(meter, 4, LV_PART_MAIN);
    lv_obj_set_style_radius(meter, 4, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(meter, 0, 0);

    /* ボタン */
    const int by = 384, bh = 72;
    lbl_rec = make_button(screen, WAVE_X, by, 240, bh, COLOR_RED, ' ', NULL);
    lbl_play = make_button(screen, WAVE_X + 260, by, 240, bh, COLOR_BUTTON, KEYS_ENTER, NULL);
    lbl_delete = make_button(screen, WAVE_X + 520, by, 240, bh, COLOR_BUTTON, KEYS_BACKSPACE, NULL);
    lbl_gain = make_button(screen, WAVE_X + 780, by, WAVE_W - 780, bh, COLOR_BUTTON, 'g', NULL);
    lv_obj_set_style_text_font(lbl_gain, &lv_font_montserrat_20, 0);

    /* 右：一覧 */
    make_label(screen, &lv_font_montserrat_28, lv_color_white(), LIST_X, 28, "Recordings");
    lbl_count = make_label(screen, &lv_font_montserrat_14, COLOR_DIM, LIST_X + 200, 40, "");
    lv_obj_t *dir = make_label(screen, &lv_font_montserrat_14, COLOR_DIM, LIST_X, 64, opt.dir);
    lv_obj_set_width(dir, LIST_W);
    lv_label_set_long_mode(dir, LV_LABEL_LONG_MODE_DOTS);

    list = lv_obj_create(screen);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, LIST_X, 92);
    lv_obj_set_size(list, LIST_W, 300);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);

    make_label(screen, &lv_font_montserrat_14, COLOR_DIM, LIST_X, 406,
               "Space  record / stop        Enter  play / stop        " LV_SYMBOL_UP " " LV_SYMBOL_DOWN "  select\n"
               "Backspace twice  delete        G  mic gain        Esc  quit");

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_set_extended(true);
    keys_source_enable(true);

    reload(NULL);
}
