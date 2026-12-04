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
#define TAPE_Y          112     /* 文章（終わったらグラフ）の枠。3 行（150 px）の上下に余白を取る */
#define TAPE_H          222
#define TEXT_W          1400    /* 文章の 1 行の幅（これを超える単語は次の行へ） */
#define TEXT_X          ((SCREEN_W - 2 * MARGIN - TEXT_W) / 2)
#define ROWS            3       /* 一度に見える行の数 */
#define ROW_H           50
#define ROW_Y           ((TAPE_H - ROWS * ROW_H) / 2)
#define LINES_MAX       256     /* 4096 文字を 1 行 16 文字に折っても足りる */
#define LINE_CHARS_MAX  160     /* 1 行の文字の数の上の限り（描くときのバッファ用） */
#define TEXT_FONT       (&lv_font_montserrat_40)
#define REFRESH_MS      100     /* 打っている間、残り時間と WPM を描き直す間隔 */
#define TIMES           4
#define SECONDS_MAX     120     /* いちばん長い回の秒数（1 秒ごとの記録の数） */
#define GRAPH_AXIS_W    64      /* グラフの左：目盛りの数字 */
#define GRAPH_LEGEND_W  150     /* グラフの右：線の説明 */
#define GRAPH_PAD       10      /* グラフの端の点が切れないように */

#define COLOR_TYPED     lv_color_white()
#define COLOR_AHEAD     lv_palette_main(LV_PALETTE_GREY)
#define COLOR_ACCENT    lv_palette_main(LV_PALETTE_ORANGE)
#define COLOR_BUTTON    lv_palette_darken(LV_PALETTE_GREY, 3)
#define COLOR_WRONG     lv_color_hex(0xFF5252)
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

static lv_obj_t *lbl_row[ROWS], *lbl_rest, *lbl_time, *lbl_status, *caret, *time_selector;

/* 文章を行に折ったもの。k 行目は line_start[k] から line_start[k + 1] の手前まで */
static int16_t line_start[LINES_MAX + 1];
static int line_count;

/* 1 秒ごとの記録（終わったあとのグラフ用）。k 番目は、打ち始めて k 秒から k+1 秒まで */
static uint8_t sec_keys[SECONDS_MAX];       /* その 1 秒に打った文字の数（間違いも含む） */
static uint8_t sec_wrong[SECONDS_MAX];      /* その 1 秒に間違えた打鍵の数 */
static int16_t sec_wpm[SECONDS_MAX];        /* その 1 秒が終わったときの WPM（始めからの平均） */
static int sec_count;                       /* 終わった秒の数 */

static lv_obj_t *tape, *graph, *chart, *chart_wrong, *lbl_axis_top, *lbl_axis_mid;
static lv_chart_series_t *ser_wpm, *ser_raw, *ser_wrong;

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

/* 文章の from から to の手前までの幅（px）。字の間の詰め（カーニング）は、次の字まで見て合わせる */
static int32_t text_width(int from, int to)
{
    int32_t w = 0;
    for (int i = from; i < to; i++)
        w += lv_font_get_glyph_width(TEXT_FONT, (uint32_t)test.text[i],
                                     i + 1 < test.len ? (uint32_t)test.text[i + 1] : 0);
    return w;
}

/* 文章を行に折る（単語の途中では折らない）。行の終わりの空白はその行に入れる：空白を打つと次の行に移る */
static void layout_lines(void)
{
    int start = 0, break_at = 0;
    int32_t w = 0;
    line_count = 0;
    line_start[0] = 0;
    for (int i = 0; i < test.len; i++) {
        char c = test.text[i];
        w += lv_font_get_glyph_width(TEXT_FONT, (uint32_t)c, i + 1 < test.len ? (uint32_t)test.text[i + 1] : 0);
        bool full = w > TEXT_W || i - start >= LINE_CHARS_MAX - 1;
        if (c != ' ' && full && break_at > start && line_count < LINES_MAX - 1) {
            line_start[++line_count] = (int16_t)break_at;
            start = break_at;
            i = start - 1;      /* 次の行に送った単語を、行の頭から測り直す */
            w = 0;
        } else if (c == ' ') {
            break_at = i + 1;
        }
    }
    line_start[++line_count] = (int16_t)test.len;
}

static void restart(void)
{
    typetest_reset(&test, durations[duration_index], new_seed());
    layout_lines();
    memset(sec_keys, 0, sizeof sec_keys);
    memset(sec_wrong, 0, sizeof sec_wrong);
    memset(sec_wpm, 0, sizeof sec_wpm);
    sec_count = 0;
    result_shown = false;
    new_best = false;
    dirty = true;
}

/* 終わった秒の WPM を記録する。まとめて何秒か過ぎていたら（確認用に時計を進めたとき）、そのぶんも埋める */
static void sample_seconds(void)
{
    if (!test.started)
        return;
    typetest_result_t r;
    typetest_result(&test, now_ms(), &r);
    int done = r.elapsed_ms / 1000;
    if (test.finished && r.elapsed_ms % 1000)
        done++;     /* 文章を打ち切って、秒の途中で終わった */
    if (done > SECONDS_MAX)
        done = SECONDS_MAX;
    for (; sec_count < done; sec_count++) {
        int s = sec_count + 1;
        sec_wpm[sec_count] = (int16_t)((r.correct * 12 + s / 2) / s);
    }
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
        uint32_t now = now_ms();
        int keys = test.keystrokes, wrong = test.wrong_keystrokes;
        typetest_char(&test, (char)key, now);
        if (test.keystrokes > keys) {
            uint32_t s = (now - test.start_ms) / 1000u;
            if (s < SECONDS_MAX) {
                sec_keys[s]++;
                if (test.wrong_keystrokes > wrong)
                    sec_wrong[s]++;
            }
        }
        dirty = true;
    }
}

/* 文章の from から to の手前までを、ラベルに出す。打った文字は、合っていれば白、間違いは赤で
 * 「打つはずだった文字」を出す（空白は _）。まだ打っていない文字は、ラベルの色（灰色）のまま。
 * ラベルの色の指定（#RRGGBB 文字#）を使う。文章は小文字と空白だけなので、# は出てこない */
static void draw_span(lv_obj_t *label, int from, int to)
{
    char buf[LINE_CHARS_MAX * 12 + 1];
    size_t n = 0;
    int in = TYPETEST_UNTYPED;      /* いま開いている色 */
    for (int i = from; i < to && i - from < LINE_CHARS_MAX; i++) {
        int mark = test.mark[i];
        if (mark != in) {
            if (in != TYPETEST_UNTYPED)
                buf[n++] = '#';
            if (mark != TYPETEST_UNTYPED)
                n += (size_t)snprintf(buf + n, sizeof buf - n, "#%s ", mark == TYPETEST_WRONG ? WRONG_HEX : "FFFFFF");
            in = mark;
        }
        buf[n++] = (mark == TYPETEST_WRONG && test.text[i] == ' ') ? '_' : test.text[i];
    }
    if (in != TYPETEST_UNTYPED)
        buf[n++] = '#';
    buf[n] = '\0';
    lv_label_set_text(label, buf);
}

/* 文章：ワープロのように、左から右へ打ち、行の終わりで次の行に移る。見えるのは 3 行で、打っている行の
 * 1 つ前の行から（1 行目を打っている間だけ、打っている行がいちばん上）。
 * 打っている行は、打ったところまでと、その先を別のラベルにする。1 つのラベルで色を替えると、
 * 替え目で字の間の詰めが変わり、打つたびに先の文字が 1〜2 px 揺れる */
static void draw_text(void)
{
    int cur = 0;
    while (cur + 1 < line_count && test.pos >= line_start[cur + 1])
        cur++;
    int first = cur > 0 ? cur - 1 : 0;
    for (int r = 0; r < ROWS; r++) {
        int line = first + r;
        if (line >= line_count)
            lv_label_set_text(lbl_row[r], "");
        else
            draw_span(lbl_row[r], line_start[line], line == cur ? test.pos : line_start[line + 1]);
    }

    int32_t x = TEXT_X + text_width(line_start[cur], test.pos);
    int32_t y = ROW_Y + (cur - first) * ROW_H;
    draw_span(lbl_rest, test.pos, line_start[cur + 1]);
    lv_obj_set_pos(lbl_rest, x, y);

    /* 打つ位置：次に打つ文字に重ねる四角 */
    int32_t w = test.pos < test.len ? text_width(test.pos, test.pos + 1) : 0;
    lv_obj_set_size(caret, w < 16 ? 16 : w, ROW_H - 6);
    lv_obj_set_pos(caret, x, y + 3);
}

/* 終わったあとのグラフ：横が時間（1 秒ごと）、縦が速さ。
 *   WPM   ：始めからの平均（結果の WPM は、この線の右の端）
 *   raw   ：その前後 3 秒に打った文字の数から出した速さ（間違いも含む。1 秒ずつだと上下が激しいのでならす）
 *   赤い点：間違えた秒 */
static void draw_graph(void)
{
    static int32_t wpm[SECONDS_MAX], raw[SECONDS_MAX], wrong[SECONDS_MAX];
    int n = sec_count < 2 ? 2 : sec_count;      /* 線を引くには 2 点いる */
    int top = 0;
    for (int k = 0; k < n; k++) {
        int keys = 0, span = 0;
        for (int j = k - 1; j <= k + 1; j++) {
            if (j >= 0 && j < n) {
                keys += sec_keys[j];
                span++;
            }
        }
        wpm[k] = sec_wpm[k < sec_count ? k : 0];
        raw[k] = (keys * 12 + span / 2) / span;
        wrong[k] = sec_wrong[k] ? 0 : LV_CHART_POINT_NONE;
        if (wpm[k] > top)
            top = wpm[k];
        if (raw[k] > top)
            top = raw[k];
    }
    top = (top / 20 + 1) * 20;      /* 横の線（4 等分）が 5 の倍数になるように */

    lv_chart_set_point_count(chart, (uint32_t)n);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, top);
    lv_chart_set_series_values(chart, ser_raw, raw, (size_t)n);
    lv_chart_set_series_values(chart, ser_wpm, wpm, (size_t)n);
    lv_chart_refresh(chart);
    lv_chart_set_point_count(chart_wrong, (uint32_t)n);
    lv_chart_set_series_values(chart_wrong, ser_wrong, wrong, (size_t)n);
    lv_chart_refresh(chart_wrong);
    lv_label_set_text_fmt(lbl_axis_top, "%d", top);
    lv_label_set_text_fmt(lbl_axis_mid, "%d", top / 2);
}

static void draw(void)
{
    uint32_t now = now_ms();
    typetest_result_t r;
    typetest_result(&test, now, &r);

    draw_text();

    int left_s = (typetest_time_left_ms(&test, now) + 999) / 1000;
    lv_label_set_text_fmt(lbl_time, "%d:%02d", left_s / 60, left_s % 60);
    lv_obj_set_style_text_color(lbl_time, test.started && !test.finished ? COLOR_ACCENT : COLOR_AHEAD, 0);

    /* 終わったら、文章の場所にグラフを出す */
    if (test.finished)
        draw_graph();
    lv_obj_set_hidden(tape, test.finished);
    lv_obj_set_hidden(graph, !test.finished);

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

static lv_obj_t *text_label(void)
{
    lv_obj_t *l = lv_label_create(tape);
    lv_label_set_recolor(l, true);
    lv_obj_set_style_text_font(l, TEXT_FONT, 0);
    lv_obj_set_style_text_color(l, COLOR_AHEAD, 0);
    return l;
}

static lv_obj_t *panel(lv_obj_t *screen)
{
    lv_obj_t *o = lv_obj_create(screen);
    lv_obj_set_pos(o, MARGIN, TAPE_Y);
    lv_obj_set_size(o, SCREEN_W - 2 * MARGIN, TAPE_H);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 16, 0);
    lv_obj_set_style_bg_color(o, lv_palette_darken(LV_PALETTE_GREY, 4), 0);
    lv_obj_set_style_clip_corner(o, true, 0);
    return o;
}

static lv_obj_t *graph_label(int32_t x, int32_t y, lv_align_t align, lv_color_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(graph);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, text);
    lv_obj_align(l, align, x, y);
    return l;
}

static lv_obj_t *graph_chart(bool lines)
{
    lv_obj_t *c = lv_chart_create(graph);
    lv_obj_set_pos(c, GRAPH_AXIS_W, 0);
    lv_obj_set_size(c, SCREEN_W - 2 * MARGIN - GRAPH_AXIS_W - GRAPH_LEGEND_W, TAPE_H);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_pad_all(c, GRAPH_PAD, 0);
    lv_obj_set_clickable(c, false);
    lv_chart_set_type(c, LV_CHART_TYPE_LINE);
    if (lines) {
        lv_chart_set_div_line_count(c, 5, 0);
        lv_obj_set_style_line_color(c, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
        lv_obj_set_style_line_width(c, 3, LV_PART_ITEMS);
        lv_obj_set_style_size(c, 0, 0, LV_PART_INDICATOR);
    } else {
        /* 点だけ（線は引かない） */
        lv_chart_set_div_line_count(c, 0, 0);
        lv_obj_set_style_line_width(c, 0, LV_PART_ITEMS);
        lv_obj_set_style_size(c, 12, 12, LV_PART_INDICATOR);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, LV_PART_INDICATOR);
    }
    return c;
}

/* 終わったあとのグラフ（始めは隠しておく）。文章と同じ場所、同じ大きさ */
static void graph_create(lv_obj_t *screen)
{
    graph = panel(screen);
    lv_obj_set_hidden(graph, true);

    chart = graph_chart(true);
    ser_raw = lv_chart_add_series(chart, COLOR_AHEAD, LV_CHART_AXIS_PRIMARY_Y);
    ser_wpm = lv_chart_add_series(chart, COLOR_ACCENT, LV_CHART_AXIS_PRIMARY_Y);
    /* 間違えた秒の点は、同じ大きさのグラフを重ねて描く（いちばん下の線の上に並ぶ） */
    chart_wrong = graph_chart(false);
    lv_chart_set_axis_range(chart_wrong, LV_CHART_AXIS_PRIMARY_Y, 0, 10);
    ser_wrong = lv_chart_add_series(chart_wrong, COLOR_WRONG, LV_CHART_AXIS_PRIMARY_Y);

    /* 左：目盛り（上の端、真ん中、0） */
    const int32_t right = -(SCREEN_W - 2 * MARGIN - GRAPH_AXIS_W) - 4;
    lbl_axis_top = graph_label(right, GRAPH_PAD - 4, LV_ALIGN_TOP_RIGHT, COLOR_AHEAD, "");
    lbl_axis_mid = graph_label(right, 0, LV_ALIGN_RIGHT_MID, COLOR_AHEAD, "");
    graph_label(right, -(GRAPH_PAD - 4), LV_ALIGN_BOTTOM_RIGHT, COLOR_AHEAD, "0");

    /* 右：線の説明 */
    const int32_t legend_x = SCREEN_W - 2 * MARGIN - GRAPH_LEGEND_W + 28;
    graph_label(legend_x, -44, LV_ALIGN_LEFT_MID, COLOR_ACCENT, "WPM");
    graph_label(legend_x, 0, LV_ALIGN_LEFT_MID, COLOR_AHEAD, "raw");
    graph_label(legend_x, 44, LV_ALIGN_LEFT_MID, COLOR_WRONG, "errors");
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

    /* 文章 */
    tape = panel(screen);
    graph_create(screen);

    /* 打つ位置の四角（文字の下に敷くので、ラベルより先に作る） */
    caret = lv_obj_create(tape);
    lv_obj_remove_style_all(caret);
    lv_obj_set_style_bg_color(caret, COLOR_ACCENT, 0);
    lv_obj_set_style_bg_opa(caret, LV_OPA_70, 0);
    lv_obj_set_style_radius(caret, 3, 0);

    for (int r = 0; r < ROWS; r++) {
        lbl_row[r] = text_label();
        lv_obj_set_pos(lbl_row[r], TEXT_X, ROW_Y + r * ROW_H);
    }
    lbl_rest = text_label();

    /* 下の段：いまの成績（終わったら結果）と、キーの案内 */
    lbl_status = lv_label_create(screen);
    lv_obj_set_style_text_font(lbl_status, &lv_font_montserrat_40, 0);
    lv_obj_align(lbl_status, LV_ALIGN_TOP_MID, 0, TAPE_Y + TAPE_H + 16);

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
    } else if (strcmp(what, "left") == 0) {
        on_key(KEYS_LEFT);
    } else if (strcmp(what, "right") == 0) {
        on_key(KEYS_RIGHT);
    } else if (strcmp(what, "finish") == 0) {
        clock_skip_ms += (uint32_t)typetest_time_left_ms(&test, now_ms());
    }
}

char practice_demo_next_char(void)
{
    return test.pos < test.len ? test.text[test.pos] : 0;
}

void practice_poll(void)
{
    keys_source_poll();
    typetest_tick(&test, now_ms());
    sample_seconds();
    if (test.finished && !result_shown)
        finished();
    bool running = test.started && !test.finished;
    if (dirty || (running && lv_tick_elaps(last_refresh_ms) >= REFRESH_MS))
        draw();
}
