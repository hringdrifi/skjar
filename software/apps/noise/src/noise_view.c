#include "noise_view.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "keys_source.h"

#define SCREEN_W    1920
#define SCREEN_H    480

/* ---- 色 ---- */
#define C_BG        0x0E1116
#define C_PANEL     0x161B22
#define C_GRID      0x2A313C
#define C_TEXT      0xE6EDF3
#define C_DIM       0x7D8590
#define C_SEG_OFF   0x1E252E
#define C_GREEN     0x3FB950
#define C_AMBER     0xE3B341
#define C_RED       0xF85149
#define C_LINE      0x58A6FF

/* 色を変える境目（dB）。85 dB は、長く聞くと耳を傷めるとされる目安 */
#define LOUD_DB     70.0
#define DANGER_DB   85.0

/* ---- 7 セグメントの数字（左） ---- */
#define DIG_X       90
#define DIG_Y       64
#define DIG_W       112
#define DIG_H       214
#define DIG_T       22          /* セグメントの太さ */
#define DIG_GAP     30          /* 数字の間 */
#define DOT_W       24

/* ---- バーのメーター（左の下） ---- */
#define BAR_X       90
#define BAR_Y       314
#define BAR_H       34
#define BAR_SEGS    50
#define BAR_PITCH   13
#define BAR_MIN_DB  20.0
#define BAR_MAX_DB  120.0
#define PEAK_HOLD_MS 1500
#define PEAK_FALL_DB_S 20.0

/* ---- グラフ（右の上） ---- */
#define CH_X        900
#define CH_Y        28
#define CH_W        980
#define CH_H        290
#define CH_POINTS   240         /* 0.5 秒ごとに 1 点 → 2 分 */
#define CH_STEP_MS  500
#define CH_MIN_DB   20
#define CH_MAX_DB   120

#define VIEW_STEP_MS 100

/* セグメント a b c d e f g の点く数字 */
static const uint8_t digit_mask[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F,
};
#define MASK_MINUS 0x40

static level_t *level;
static void (*on_quit)(void);
static bool mic_ok = true;

static lv_obj_t *seg[4][7];     /* 百・十・一・小数第 1 位 */
static lv_obj_t *dot;
static lv_obj_t *unit_label, *time_label;
static lv_obj_t *bar[BAR_SEGS];
static lv_obj_t *stat_value[4];
static lv_obj_t *note_label;
static lv_obj_t *weight_btn_label, *time_btn_label;
static lv_obj_t *chart;
static lv_chart_series_t *series;

static uint32_t last_view_ms, last_chart_ms;
static bool started;
static double peak_db = -1.0;
static uint32_t peak_ms;

static lv_color_t zone_color(double db)
{
    return lv_color_hex(db >= DANGER_DB ? C_RED : db >= LOUD_DB ? C_AMBER : C_GREEN);
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_clickable(o, false);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}

/* ---- 7 セグメント ---- */

static void make_digit(lv_obj_t *scr, int i, int ox)
{
    int t = DIG_T, w = DIG_W, h = DIG_H, v = (h - 3 * t) / 2, g = 3;
    int oy = DIG_Y;
    /* a b c d e f g */
    seg[i][0] = box(scr, ox + t, oy, w - 2 * t, t, C_SEG_OFF);
    seg[i][1] = box(scr, ox + w - t, oy + t + g, t, v - 2 * g, C_SEG_OFF);
    seg[i][2] = box(scr, ox + w - t, oy + 2 * t + v + g, t, v - 2 * g, C_SEG_OFF);
    seg[i][3] = box(scr, ox + t, oy + h - t, w - 2 * t, t, C_SEG_OFF);
    seg[i][4] = box(scr, ox, oy + 2 * t + v + g, t, v - 2 * g, C_SEG_OFF);
    seg[i][5] = box(scr, ox, oy + t + g, t, v - 2 * g, C_SEG_OFF);
    seg[i][6] = box(scr, ox + t, oy + t + v, w - 2 * t, t, C_SEG_OFF);
    for (int k = 0; k < 7; k++)
        lv_obj_set_style_radius(seg[i][k], t / 2, 0);
}

static void show_digit(int i, uint8_t mask, lv_color_t on)
{
    for (int k = 0; k < 7; k++)
        lv_obj_set_style_bg_color(seg[i][k], (mask >> k) & 1 ? on : lv_color_hex(C_SEG_OFF), 0);
}

/* db を「123.4」の形で出す。db < 0 なら「---.-」（マイクなし） */
static void show_number(double db)
{
    if (db < 0.0) {
        lv_color_t dim = lv_color_hex(C_DIM);
        for (int i = 0; i < 4; i++)
            show_digit(i, i == 0 ? 0 : MASK_MINUS, dim);
        lv_obj_set_style_bg_color(dot, lv_color_hex(C_SEG_OFF), 0);
        return;
    }
    int tenths = (int)lrint(db * 10.0);
    if (tenths > 9999)
        tenths = 9999;
    lv_color_t on = zone_color(db);
    int d[4] = { tenths / 1000, tenths / 100 % 10, tenths / 10 % 10, tenths % 10 };
    show_digit(0, d[0] ? digit_mask[d[0]] : 0, on);
    show_digit(1, d[0] || d[1] ? digit_mask[d[1]] : 0, on);
    show_digit(2, digit_mask[d[2]], on);
    show_digit(3, digit_mask[d[3]], on);
    lv_obj_set_style_bg_color(dot, on, 0);
}

/* ---- バー ---- */

static int bar_index(double db)
{
    return (int)floor((db - BAR_MIN_DB) / (BAR_MAX_DB - BAR_MIN_DB) * BAR_SEGS);
}

static void show_bar(double db, double peak)
{
    int lit = db < 0.0 ? -1 : bar_index(db);
    int pk = peak < 0.0 ? -1 : bar_index(peak);
    for (int i = 0; i < BAR_SEGS; i++) {
        double seg_db = BAR_MIN_DB + (i + 0.5) * (BAR_MAX_DB - BAR_MIN_DB) / BAR_SEGS;
        bool on = i <= lit || i == pk;
        lv_obj_set_style_bg_color(bar[i], on ? zone_color(seg_db) : lv_color_hex(C_SEG_OFF), 0);
    }
}

/* ---- 数字の下の文字 ---- */

static const char *describe(double db)
{
    if (db < 32) return "Near the microphone's own noise floor";
    if (db < 40) return "Very quiet: a bedroom at night";
    if (db < 50) return "Quiet: a library, a quiet office";
    if (db < 60) return "Moderate: an office, light rain";
    if (db < 70) return "Conversation, a busy restaurant";
    if (db < 80) return "Loud: a vacuum cleaner, a busy street";
    if (db < 85) return "Very loud: heavy traffic";
    if (db < 100) return "Can harm hearing over long exposure";
    return "Harmful: limit exposure to minutes";
}

static void format_db(char *buf, size_t n, double db)
{
    if (db < 0.0)
        snprintf(buf, n, "--.-");
    else
        snprintf(buf, n, "%.1f", db);
}

static void show_labels(void)
{
    char buf[48];
    snprintf(buf, sizeof buf, "dB%s", level_weight_name(level->weight));
    lv_label_set_text(unit_label, buf);
    lv_label_set_text(time_label, level_time_name(level->time));
    snprintf(buf, sizeof buf, "Weight %s  (W)", level_weight_name(level->weight));
    lv_label_set_text(weight_btn_label, buf);
    snprintf(buf, sizeof buf, "%s  (T)", level->time == LEVEL_SLOW ? "Slow" : "Fast");
    lv_label_set_text(time_btn_label, buf);
}

static void refresh(void)
{
    double now = mic_ok ? level_now_db(level) : -1.0;
    show_number(now);
    show_bar(now, mic_ok ? peak_db : -1.0);

    char buf[32];
    format_db(buf, sizeof buf, mic_ok ? level_max_db(level) : -1.0);
    lv_label_set_text(stat_value[0], buf);
    format_db(buf, sizeof buf, mic_ok ? level_min_db(level) : -1.0);
    lv_label_set_text(stat_value[1], buf);
    format_db(buf, sizeof buf, mic_ok ? level_leq_db(level) : -1.0);
    lv_label_set_text(stat_value[2], buf);
    unsigned s = (unsigned)level_elapsed_s(level);
    if (s >= 3600)
        snprintf(buf, sizeof buf, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    else
        snprintf(buf, sizeof buf, "%u:%02u", s / 60, s % 60);
    lv_label_set_text(stat_value[3], buf);

    if (!mic_ok) {
        lv_label_set_text(note_label, "No microphone");
        lv_obj_set_style_text_color(note_label, lv_color_hex(C_RED), 0);
    } else {
        lv_label_set_text(note_label, describe(now));
        lv_obj_set_style_text_color(note_label, now >= DANGER_DB ? lv_color_hex(C_RED) : lv_color_hex(C_TEXT), 0);
    }
}

/* ---- 操作 ---- */

static void clear_history(void)
{
    lv_chart_set_all_values(chart, series, LV_CHART_POINT_NONE);
    level_take_slice_db(level);
    peak_db = -1.0;
}

static void next_weight(void)
{
    level_set_weight(level, (level_weight_t)((level->weight + 1) % LEVEL_WEIGHTS));
    clear_history();
    show_labels();
    refresh();
}

static void next_time(void)
{
    level_set_time(level, level->time == LEVEL_FAST ? LEVEL_SLOW : LEVEL_FAST);
    show_labels();
    refresh();
}

static void reset_stats(void)
{
    level_reset(level);
    refresh();
}

static void on_key(uint32_t key)
{
    switch (key) {
    case 'w': case 'W': next_weight(); break;
    case 't': case 'T': case 'f': case 'F': case 's': case 'S': next_time(); break;
    case 'r': case 'R': case ' ': reset_stats(); break;
    case KEYS_ESC: if (on_quit) on_quit(); break;
    default: break;
    }
}

static void button_cb(lv_event_t *e)
{
    void (*fn)(void) = (void (*)(void))lv_event_get_user_data(e);
    if (fn)
        fn();
}

static lv_obj_t *button(lv_obj_t *scr, int x, int y, int w, int h, void (*fn)(void), lv_obj_t **label_out)
{
    lv_obj_t *b = lv_button_create(scr);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_GRID), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(C_GRID), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, button_cb, LV_EVENT_CLICKED, (void *)fn);
    lv_obj_t *l = text(b, &lv_font_montserrat_20, C_TEXT, "");
    lv_obj_center(l);
    if (label_out)
        *label_out = l;
    return b;
}

static void quit_cb(void)
{
    if (on_quit)
        on_quit();
}

/* ---- 作る ---- */

void noise_view_create(lv_obj_t *scr, level_t *lv, void (*quit)(void))
{
    level = lv;
    on_quit = quit;

    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    /* 終わるボタン（左上）。skjar-run と同じ */
    lv_obj_t *quit_btn = lv_button_create(scr);
    lv_obj_set_size(quit_btn, 56, 56);
    lv_obj_set_pos(quit_btn, 14, 14);
    lv_obj_set_style_radius(quit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(quit_btn, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_shadow_width(quit_btn, 0, 0);
    lv_obj_add_event_cb(quit_btn, button_cb, LV_EVENT_CLICKED, (void *)quit_cb);
    lv_obj_t *x = text(quit_btn, &lv_font_montserrat_20, C_TEXT, LV_SYMBOL_CLOSE);
    lv_obj_center(x);

    lv_obj_t *title = text(scr, &lv_font_montserrat_20, C_DIM, "SOUND LEVEL");
    lv_obj_set_pos(title, DIG_X, 24);

    /* 数字：百・十・一 . 小数 */
    int ox = DIG_X;
    for (int i = 0; i < 3; i++) {
        make_digit(scr, i, ox);
        ox += DIG_W + DIG_GAP;
    }
    ox -= DIG_GAP - 10;
    dot = box(scr, ox, DIG_Y + DIG_H - DOT_W, DOT_W, DOT_W, C_SEG_OFF);
    lv_obj_set_style_radius(dot, DOT_W / 2, 0);
    ox += DOT_W + 16;
    make_digit(scr, 3, ox);
    ox += DIG_W + 34;

    unit_label = text(scr, &lv_font_montserrat_40, C_TEXT, "dBA");
    lv_obj_set_pos(unit_label, ox, DIG_Y + 6);
    time_label = text(scr, &lv_font_montserrat_28, C_DIM, "FAST");
    lv_obj_set_pos(time_label, ox, DIG_Y + 62);

    /* バーと目盛り */
    for (int i = 0; i < BAR_SEGS; i++)
        bar[i] = box(scr, BAR_X + i * BAR_PITCH, BAR_Y, BAR_PITCH - 3, BAR_H, C_SEG_OFF);
    for (int v = (int)BAR_MIN_DB; v <= (int)BAR_MAX_DB; v += 10) {
        char buf[8];
        snprintf(buf, sizeof buf, "%d", v);
        lv_obj_t *l = text(scr, &lv_font_montserrat_14, C_DIM, buf);
        int px = BAR_X + (int)((v - BAR_MIN_DB) / (BAR_MAX_DB - BAR_MIN_DB) * BAR_SEGS * BAR_PITCH);
        lv_obj_set_pos(l, px - 10, BAR_Y + BAR_H + 6);
    }

    /* ボタン */
    button(scr, BAR_X, 404, 230, 58, next_weight, &weight_btn_label);
    button(scr, BAR_X + 250, 404, 180, 58, next_time, &time_btn_label);
    lv_obj_t *reset_label;
    button(scr, BAR_X + 450, 404, 200, 58, reset_stats, &reset_label);
    lv_label_set_text(reset_label, "Reset  (R)");

    /* グラフ */
    chart = lv_chart_create(scr);
    lv_obj_set_pos(chart, CH_X, CH_Y);
    lv_obj_set_size(chart, CH_W, CH_H);
    lv_obj_set_style_bg_color(chart, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chart, 0, 0);
    lv_obj_set_style_radius(chart, 0, 0);
    lv_obj_set_style_pad_all(chart, 0, 0);
    lv_obj_set_style_line_color(chart, lv_color_hex(C_GRID), LV_PART_MAIN);
    lv_obj_set_style_line_width(chart, 3, LV_PART_ITEMS);
    lv_obj_set_style_width(chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_height(chart, 0, LV_PART_INDICATOR);
    lv_obj_set_clickable(chart, false);
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, CH_POINTS);
    lv_chart_set_update_mode(chart, LV_CHART_UPDATE_MODE_SHIFT);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, CH_MIN_DB * 10, CH_MAX_DB * 10);
    lv_chart_set_div_line_count(chart, (CH_MAX_DB - CH_MIN_DB) / 10 + 1, 5);
    series = lv_chart_add_series(chart, lv_color_hex(C_LINE), LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_all_values(chart, series, LV_CHART_POINT_NONE);

    /* 85 dB の線 */
    int y85 = CH_Y + (int)((CH_MAX_DB - DANGER_DB) / (CH_MAX_DB - CH_MIN_DB) * CH_H);
    lv_obj_t *danger = box(scr, CH_X, y85 - 1, CH_W, 2, C_RED);
    lv_obj_set_style_bg_opa(danger, LV_OPA_60, 0);
    lv_obj_t *dl = text(scr, &lv_font_montserrat_14, C_RED, "85");
    lv_obj_set_pos(dl, CH_X + CH_W - 26, y85 - 20);

    for (int v = CH_MIN_DB; v <= CH_MAX_DB; v += 20) {
        char buf[8];
        snprintf(buf, sizeof buf, "%d", v);
        lv_obj_t *l = text(scr, &lv_font_montserrat_14, C_DIM, buf);
        lv_obj_set_width(l, 40);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(l, CH_X - 50, CH_Y + (int)((double)(CH_MAX_DB - v) / (CH_MAX_DB - CH_MIN_DB) * CH_H) - 9);
    }
    static const char *const xlab[] = { "-2 min", "-90 s", "-60 s", "-30 s", "now" };
    for (int i = 0; i < 5; i++) {
        lv_obj_t *l = text(scr, &lv_font_montserrat_14, C_DIM, xlab[i]);
        int px = CH_X + CH_W * i / 4;
        lv_obj_update_layout(l);
        int w = lv_obj_get_width(l);
        lv_obj_set_pos(l, i == 0 ? px : i == 4 ? px - w : px - w / 2, CH_Y + CH_H + 4);
    }

    /* 数値の欄 */
    static const char *const caps[] = { "MAX", "MIN", "LEQ", "TIME" };
    for (int i = 0; i < 4; i++) {
        int cx = CH_X + i * 170;
        lv_obj_t *c = text(scr, &lv_font_montserrat_20, C_DIM, caps[i]);
        lv_obj_set_pos(c, cx, 362);
        stat_value[i] = text(scr, &lv_font_montserrat_40, C_TEXT, "--.-");
        lv_obj_set_pos(stat_value[i], cx, 392);
    }
    note_label = text(scr, &lv_font_montserrat_28, C_TEXT, "");
    lv_label_set_long_mode(note_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(note_label, CH_X + CH_W - (CH_X + 4 * 170) );
    lv_obj_set_pos(note_label, CH_X + 4 * 170, 368);

    show_labels();
    show_number(-1.0);

    keys_source_open(lv_obj_get_display(scr), on_key);
    keys_source_enable(true);
}

void noise_view_set_mic(bool ok)
{
    mic_ok = ok;
    refresh();
}

void noise_view_tick(uint32_t now_ms)
{
    if (!started) {
        started = true;
        last_view_ms = now_ms;
        last_chart_ms = now_ms;
        refresh();
        return;
    }
    if (now_ms - last_view_ms >= VIEW_STEP_MS) {
        double dt = (now_ms - last_view_ms) / 1000.0;
        last_view_ms = now_ms;
        double now = level_now_db(level);
        if (now >= peak_db) {
            peak_db = now;
            peak_ms = now_ms;
        } else if (now_ms - peak_ms > PEAK_HOLD_MS) {
            peak_db -= PEAK_FALL_DB_S * dt;
            if (peak_db < now)
                peak_db = now;
        }
        refresh();
    }
    while (now_ms - last_chart_ms >= CH_STEP_MS) {
        last_chart_ms += CH_STEP_MS;
        double db = level_take_slice_db(level);
        if (!mic_ok || db < 0.0) {
            lv_chart_set_next_value(chart, series, LV_CHART_POINT_NONE);
            continue;
        }
        if (db < CH_MIN_DB)
            db = CH_MIN_DB;
        if (db > CH_MAX_DB)
            db = CH_MAX_DB;
        lv_chart_set_next_value(chart, series, (int32_t)lrint(db * 10.0));
    }
}

void noise_view_poll(void)
{
    keys_source_poll();
}
