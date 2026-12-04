#include "practice.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "keys_source.h"
#include "typetest.h"

#define COUNT(a)        (sizeof(a) / sizeof((a)[0]))

#define SCREEN_W        1920
#define MARGIN          24
#define TOP_Y           20
#define TOP_H           76
#define TAPE_Y          140
#define TAPE_H          160
#define TAPE_BACK       56      /* 線の左に出す、打った文字の数（はみ出したぶんは切れる） */
#define TAPE_AHEAD      72      /* 線の右に出す、これから打つ文字の数 */
#define CARET_W         4
#define REFRESH_MS      100     /* 打っている間、残り時間と WPM を描き直す間隔 */
#define TIMES           4

#define COLOR_TYPED     lv_color_white()
#define COLOR_AHEAD     lv_palette_main(LV_PALETTE_GREY)
#define COLOR_ACCENT    lv_palette_main(LV_PALETTE_ORANGE)
#define COLOR_BUTTON    lv_palette_darken(LV_PALETTE_GREY, 3)
#define WRONG_HEX       "FF5252"

static const int durations[TIMES] = { 15, 30, 60, 120 };
static int best_wpm[TIMES];         /* その秒数での最高の WPM（まだなら 0） */
static char conf_file[600];
static void (*quit_cb)(void);

static typetest_t test;
static int duration_index = 1;
static bool dirty = true;
static bool result_shown;
static bool new_best;
static uint32_t last_refresh_ms;
static uint32_t clock_skip_ms;      /* 確認用：時計を先へ進めたぶん（practice_demo_key の finish） */

static lv_obj_t *lbl_typed, *lbl_ahead, *lbl_time, *lbl_status, *caret, *time_selector;

static uint32_t now_ms(void)
{
    return lv_tick_get() + clock_skip_ms;
}

/* ---- 選んだ時間と最高の WPM：time=30、best_30=62 のように書く ---- */

static void conf_load(void)
{
    FILE *f = fopen(conf_file, "r");
    if (!f)
        return;     /* まだ保存していない */
    char line[64];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        int v = atoi(eq + 1);
        for (int i = 0; i < TIMES; i++) {
            if (strcmp(line, "time") == 0 && v == durations[i])
                duration_index = i;
            if (strncmp(line, "best_", 5) == 0 && atoi(line + 5) == durations[i] && v > 0 && v < 1000)
                best_wpm[i] = v;
        }
    }
    fclose(f);
}

static void conf_save(void)
{
    if (!conf_file[0])
        return;
    FILE *f = fopen(conf_file, "w");
    if (!f) {
        fprintf(stderr, "skjar-type: cannot write %s\n", conf_file);
        return;
    }
    fprintf(f, "time=%d\n", durations[duration_index]);
    for (int i = 0; i < TIMES; i++)
        if (best_wpm[i] > 0)
            fprintf(f, "best_%d=%d\n", durations[i], best_wpm[i]);
    fclose(f);
}

/* ---- 練習 ---- */

static uint32_t new_seed(void)
{
    static uint32_t n;
    return (uint32_t)time(NULL) * 2654435761u ^ lv_tick_get() ^ (++n << 16);
}

static void restart(void)
{
    typetest_reset(&test, durations[duration_index], new_seed());
    result_shown = false;
    new_best = false;
    dirty = true;
}

/* 終わった：最高の WPM を覚える。でたらめに叩いた回が残らないよう、正確さが 80% 以上のときだけ */
static void finished(void)
{
    typetest_result_t r;
    typetest_result(&test, now_ms(), &r);
    int *best = &best_wpm[duration_index];
    if (r.accuracy >= 80 && r.wpm > *best) {
        *best = r.wpm;
        new_best = true;
        conf_save();
    }
    result_shown = true;
    dirty = true;
}

static void set_duration(int index)
{
    if (index < 0 || index >= TIMES || index == duration_index)
        return;
    lv_buttonmatrix_clear_button_ctrl(time_selector, (uint32_t)duration_index, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_buttonmatrix_set_button_ctrl(time_selector, (uint32_t)index, LV_BUTTONMATRIX_CTRL_CHECKED);
    duration_index = index;
    conf_save();
    restart();
}

static void on_key(uint32_t key)
{
    if (key == KEYS_ESC) {
        if (quit_cb)
            quit_cb();
    } else if (key == KEYS_ENTER) {
        restart();
    } else if (key == KEYS_LEFT || key == KEYS_RIGHT) {
        /* 打っている途中に触れても、その回が消えないように */
        if (!test.started || test.finished)
            set_duration(duration_index + (key == KEYS_RIGHT ? 1 : -1));
    } else if (key == KEYS_BACKSPACE) {
        typetest_backspace(&test);
        dirty = true;
    } else {
        typetest_char(&test, (char)key, now_ms());
        dirty = true;
    }
}

/* 線の左：打った文字。合っていれば白、間違いは赤で「打つはずだった文字」を出す（空白は _）。
 * ラベルの色の指定（#RRGGBB 文字#）を使う。文章は小文字と空白だけなので、# は出てこない */
static void draw_typed(void)
{
    char buf[TAPE_BACK * 12 + 1];
    size_t n = 0;
    int from = test.pos > TAPE_BACK ? test.pos - TAPE_BACK : 0;
    bool in_wrong = false;
    for (int i = from; i < test.pos; i++) {
        bool wrong = test.mark[i] == TYPETEST_WRONG;
        if (wrong && !in_wrong)
            n += (size_t)snprintf(buf + n, sizeof buf - n, "#" WRONG_HEX " ");
        else if (!wrong && in_wrong)
            buf[n++] = '#';
        in_wrong = wrong;
        buf[n++] = (wrong && test.text[i] == ' ') ? '_' : test.text[i];
    }
    if (in_wrong)
        buf[n++] = '#';
    buf[n] = '\0';
    lv_label_set_text(lbl_typed, buf);
}

static void draw_ahead(void)
{
    char buf[TAPE_AHEAD + 1];
    int n = test.len - test.pos;
    if (n > TAPE_AHEAD)
        n = TAPE_AHEAD;
    memcpy(buf, test.text + test.pos, (size_t)n);
    buf[n] = '\0';
    lv_label_set_text(lbl_ahead, buf);
}

static void draw(void)
{
    uint32_t now = now_ms();
    typetest_result_t r;
    typetest_result(&test, now, &r);

    draw_typed();
    draw_ahead();

    int left_s = (typetest_time_left_ms(&test, now) + 999) / 1000;
    lv_label_set_text_fmt(lbl_time, "%d:%02d", left_s / 60, left_s % 60);
    lv_obj_set_style_text_color(lbl_time, test.started && !test.finished ? COLOR_ACCENT : COLOR_AHEAD, 0);
    lv_obj_set_style_bg_color(caret, test.finished ? COLOR_AHEAD : COLOR_ACCENT, 0);

    int best = best_wpm[duration_index];
    if (test.finished) {
        char tail[48] = "";
        if (new_best)
            snprintf(tail, sizeof tail, "      new best!");
        else if (best > 0)
            snprintf(tail, sizeof tail, "      best %d", best);
        lv_label_set_text_fmt(lbl_status, "%d WPM      raw %d      accuracy %d%%%s", r.wpm, r.raw_wpm, r.accuracy,
                              tail);
        lv_obj_set_style_text_color(lbl_status, COLOR_TYPED, 0);
    } else if (test.started) {
        lv_label_set_text_fmt(lbl_status, "%d WPM      %d%%", r.wpm, r.accuracy);
        lv_obj_set_style_text_color(lbl_status, COLOR_AHEAD, 0);
    } else {
        if (best > 0)
            lv_label_set_text_fmt(lbl_status, "Type to start      best %d WPM", best);
        else
            lv_label_set_text(lbl_status, "Type to start");
        lv_obj_set_style_text_color(lbl_status, COLOR_AHEAD, 0);
    }

    dirty = false;
    last_refresh_ms = lv_tick_get();
}

/* ---- 画面 ---- */

static void time_selector_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(e));
    if (id >= COUNT(durations))
        return;
    duration_index = (int)id;
    conf_save();
    restart();
}

static void restart_cb(lv_event_t *e)
{
    (void)e;
    restart();
}

static void quit_button_cb(lv_event_t *e)
{
    (void)e;
    if (quit_cb)
        quit_cb();
}

static void top_button(lv_obj_t *parent, int32_t x, int32_t w, const char *label, lv_event_cb_t cb)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, w, TOP_H);
    lv_obj_set_pos(btn, x, TOP_Y);
    lv_obj_set_style_bg_color(btn, COLOR_BUTTON, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, label);
    lv_obj_center(l);
}

/* 帯の半分。中身（1 行の文字）がはみ出したぶんは、この箱で切れる */
static lv_obj_t *tape_half(lv_obj_t *tape, int32_t x, int32_t w)
{
    lv_obj_t *o = lv_obj_create(tape);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, 0);
    lv_obj_set_size(o, w, TAPE_H);
    lv_obj_set_scrollable(o, false);
    return o;
}

void practice_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void))
{
    quit_cb = quit;
    if (conf_path) {
        snprintf(conf_file, sizeof conf_file, "%s", conf_path);
        conf_load();
    }
    lv_obj_set_scrollable(screen, false);
    lv_obj_set_style_pad_all(screen, 0, 0);

    /* 上の段：時間を選ぶ、残り時間、やり直す、終わる */
    static const char *time_map[] = { "15 s", "30 s", "60 s", "120 s", "" };
    time_selector = lv_buttonmatrix_create(screen);
    lv_buttonmatrix_set_map(time_selector, time_map);
    lv_buttonmatrix_set_button_ctrl_all(time_selector, LV_BUTTONMATRIX_CTRL_CHECKABLE | LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_buttonmatrix_set_one_checked(time_selector, true);
    lv_buttonmatrix_set_button_ctrl(time_selector, (uint32_t)duration_index, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_set_pos(time_selector, MARGIN, TOP_Y);
    lv_obj_set_size(time_selector, 560, TOP_H);
    lv_obj_set_style_pad_all(time_selector, 4, 0);
    lv_obj_add_event_cb(time_selector, time_selector_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lbl_time = lv_label_create(screen);
    lv_obj_set_style_text_font(lbl_time, &lv_font_montserrat_40, 0);
    lv_obj_align(lbl_time, LV_ALIGN_TOP_MID, 0, TOP_Y + 14);

    top_button(screen, SCREEN_W - MARGIN - 200 - 16 - 280, 280, LV_SYMBOL_REFRESH "  New words", restart_cb);
    top_button(screen, SCREEN_W - MARGIN - 200, 200, LV_SYMBOL_CLOSE "  Quit", quit_button_cb);

    /* 文章の帯 */
    lv_obj_t *tape = lv_obj_create(screen);
    lv_obj_set_pos(tape, MARGIN, TAPE_Y);
    lv_obj_set_size(tape, SCREEN_W - 2 * MARGIN, TAPE_H);
    lv_obj_set_scrollable(tape, false);
    lv_obj_set_style_pad_all(tape, 0, 0);
    lv_obj_set_style_border_width(tape, 0, 0);
    lv_obj_set_style_radius(tape, 16, 0);
    lv_obj_set_style_bg_color(tape, lv_palette_darken(LV_PALETTE_GREY, 4), 0);
    lv_obj_set_style_clip_corner(tape, true, 0);

    const int32_t half = (SCREEN_W - 2 * MARGIN) / 2;
    lv_obj_t *left = tape_half(tape, 0, half - CARET_W / 2);
    lbl_typed = lv_label_create(left);
    lv_label_set_recolor(lbl_typed, true);
    lv_obj_set_style_text_font(lbl_typed, &lv_font_montserrat_40, 0);
    lv_obj_set_style_text_color(lbl_typed, COLOR_TYPED, 0);
    lv_obj_align(lbl_typed, LV_ALIGN_RIGHT_MID, -2, 0);

    lv_obj_t *right = tape_half(tape, half + CARET_W / 2, half - CARET_W / 2);
    lbl_ahead = lv_label_create(right);
    lv_obj_set_style_text_font(lbl_ahead, &lv_font_montserrat_40, 0);
    lv_obj_set_style_text_color(lbl_ahead, COLOR_AHEAD, 0);
    lv_obj_align(lbl_ahead, LV_ALIGN_LEFT_MID, 2, 0);

    /* 打つ位置の線（真ん中から動かない） */
    caret = lv_obj_create(tape);
    lv_obj_remove_style_all(caret);
    lv_obj_set_size(caret, CARET_W, 64);
    lv_obj_set_style_bg_opa(caret, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(caret, CARET_W / 2, 0);
    lv_obj_align(caret, LV_ALIGN_CENTER, 0, 0);

    /* 下の段：いまの成績（終わったら結果）と、キーの案内 */
    lbl_status = lv_label_create(screen);
    lv_obj_set_style_text_font(lbl_status, &lv_font_montserrat_40, 0);
    lv_obj_align(lbl_status, LV_ALIGN_TOP_MID, 0, TAPE_Y + TAPE_H + 34);

    lv_obj_t *note = lv_label_create(screen);
    lv_obj_set_style_text_font(note, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(note, COLOR_AHEAD, 0);
    lv_label_set_text(note, "Backspace: fix      Enter: new words      Left / Right: time      Esc: quit");
    lv_obj_align(note, LV_ALIGN_BOTTOM_MID, 0, -16);

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_enable(true);
    restart();
    draw();
}

void practice_demo_key(const char *what)
{
    if (strcmp(what, "next") == 0) {
        if (test.pos < test.len)
            on_key((uint32_t)test.text[test.pos]);
    } else if (strcmp(what, "miss") == 0) {
        on_key('~');
    } else if (strcmp(what, "bs") == 0) {
        on_key(KEYS_BACKSPACE);
    } else if (strcmp(what, "new") == 0) {
        on_key(KEYS_ENTER);
    } else if (strcmp(what, "finish") == 0) {
        clock_skip_ms += (uint32_t)typetest_time_left_ms(&test, now_ms());
    }
}

void practice_poll(void)
{
    keys_source_poll();
    typetest_tick(&test, now_ms());
    if (test.finished && !result_shown)
        finished();
    bool running = test.started && !test.finished;
    if (dirty || (running && lv_tick_elaps(last_refresh_ms) >= REFRESH_MS))
        draw();
}
