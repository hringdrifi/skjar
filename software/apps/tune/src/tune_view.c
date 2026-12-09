/*
 * skjar-tune の画面。ラックに積むオーディオ機器の前面パネルに見立てる（1920 × 480）：
 *
 *   耳（ねじ穴）｜ VFD の窓：音名・♯・オクターブ・周波数・セント ｜ 針のメーター ｜ ランプ・A4・入力 ｜ 耳
 *
 * 字は Montserrat（40 px まで）しかないので、大きな音名と数字は 7 セグメントを四角で組んで描く
 * （消えているセグメントもうっすら見せて、蛍光表示管らしくする）。CM0 はソフトウェアで描くので、
 * 変わったセグメント・ランプ・LED だけ色を替え、ふだん動くのは針（lv_line 1 本）だけにする。
 *
 * キー：← → か , . か - = で基準の A4 を 1 Hz ずつ（430〜450 Hz）、0 で 440 Hz に戻す。Esc で終わる。
 */
#include "tune_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "keys_source.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SCREEN_W    1920
#define SCREEN_H    480

#define A4_MIN      430
#define A4_MAX      450
#define A4_DEFAULT  440
#define HOLD_MS     1500    /* 音が消えてから、表示を残す時間 */
#define IN_TUNE     3.0     /* この範囲（セント）なら合っている */
#define MIN_CLARITY 0.75    /* これよりぼやけた音は使わない（雑音や和音） */
#define METER_DEG   48.0    /* ±50 セントで針が振れる角度 */
#define REST_CENTS  -54.0   /* 音がないときの針（左の止め） */
#define LEVEL_LEDS  24

/* ---- 色 ---- */

#define C_PANEL_TOP   0x3A3C41
#define C_PANEL_BOT   0x1E1F22
#define C_EAR         0x45474D
#define C_HOLE        0x0A0A0B
#define C_SILK        0xB4B8BF   /* パネルに刷った字 */
#define C_SILK_DIM    0x7D828A
#define C_GLASS       0x040807
#define C_VFD         0x6DF5DF   /* 蛍光表示管の青緑 */
#define C_VFD_GHOST   0x0F2824
#define C_VFD_DIM     0x2F8C7D
#define C_FACE_TOP    0xF6EACB   /* メーターの盤（後ろから電球で照らした色） */
#define C_FACE_BOT    0xE2CC96
#define C_INK         0x2A2216
#define C_NEEDLE      0xB8241B
#define C_RED_ON      0xFF3B2F
#define C_RED_OFF     0x3A1210
#define C_GREEN_ON    0x45FF72
#define C_GREEN_OFF   0x0F2D16
#define C_YELLOW_ON   0xFFD23A
#define C_YELLOW_OFF  0x352B0C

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
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    lv_obj_set_pos(l, x, y);
    return l;
}

/* 幅 w の中で真ん中に置く字 */
static lv_obj_t *text_centered(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s,
                               int x, int y, int w)
{
    lv_obj_t *l = text(parent, font, color, s, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

/* ---- 7 セグメント ---- */

enum { SEG_A = 1, SEG_B = 2, SEG_C = 4, SEG_D = 8, SEG_E = 16, SEG_F = 32, SEG_G = 64 };

static int seg_code(char c)
{
    switch (c) {
    case '0': return 0x3F;
    case '1': return 0x06;
    case '2': return 0x5B;
    case '3': return 0x4F;
    case '4': return 0x66;
    case '5': return 0x6D;
    case '6': return 0x7D;
    case '7': return 0x07;
    case '8': return 0x7F;
    case '9': return 0x6F;
    case 'A': return 0x77;
    case 'B': return 0x7C;      /* b */
    case 'C': return 0x39;
    case 'D': return 0x5E;      /* d */
    case 'E': return 0x79;
    case 'F': return 0x71;
    case 'G': return 0x3D;
    case '-': return SEG_G;
    default:  return 0;
    }
}

typedef struct {
    lv_obj_t *seg[7];
    lv_obj_t *dp;
    int code;                   /* 今点いているセグメント（−1 は未設定） */
    bool dp_on;
} digit_t;

static void digit_create(digit_t *d, lv_obj_t *parent, int x, int y, int w, int h, int t, bool with_dp)
{
    int g = t / 6 + 1;                          /* セグメントの間のすき間 */
    int hw = w - 2 * t - 2 * g;                 /* 横のセグメントの長さ */
    int vh = h / 2 - t / 2 - 2 * g;             /* 縦のセグメントの長さ */
    int r = t / 2;
    struct { int x, y, w, h; } s[7] = {
        { x + t + g, y, hw, t },                        /* a */
        { x + w - t, y + t / 2 + g, t, vh },            /* b */
        { x + w - t, y + h / 2 + g, t, vh },            /* c */
        { x + t + g, y + h - t, hw, t },                /* d */
        { x, y + h / 2 + g, t, vh },                    /* e */
        { x, y + t / 2 + g, t, vh },                    /* f */
        { x + t + g, y + h / 2 - t / 2, hw, t },        /* g */
    };
    for (int i = 0; i < 7; i++)
        d->seg[i] = box(parent, s[i].x, s[i].y, s[i].w, s[i].h, C_VFD_GHOST, r);
    d->dp = with_dp ? box(parent, x + w + t / 2, y + h - t, t, t, C_VFD_GHOST, r) : NULL;
    d->code = -1;
    d->dp_on = false;
}

static void digit_set(digit_t *d, char c, bool dp)
{
    int code = seg_code(c);
    if (code != d->code) {
        for (int i = 0; i < 7; i++) {
            bool on = (code >> i) & 1;
            if (d->code < 0 || on != (((d->code >> i) & 1) != 0))
                lv_obj_set_style_bg_color(d->seg[i], lv_color_hex(on ? C_VFD : C_VFD_GHOST), 0);
        }
        d->code = code;
    }
    if (d->dp && dp != d->dp_on) {
        lv_obj_set_style_bg_color(d->dp, lv_color_hex(dp ? C_VFD : C_VFD_GHOST), 0);
        d->dp_on = dp;
    }
}

/* いくつかの四角でできた記号（♯、＋/−）。点けるか消すかだけ */
typedef struct {
    lv_obj_t *part[4];
    int count;
    int on;                     /* 点いている部品のビット（−1 は未設定） */
} glyph_t;

static void glyph_set(glyph_t *gl, int on)
{
    if (on == gl->on)
        return;
    for (int i = 0; i < gl->count; i++)
        lv_obj_set_style_bg_color(gl->part[i], lv_color_hex((on >> i) & 1 ? C_VFD : C_VFD_GHOST), 0);
    gl->on = on;
}

/* ---- ランプ ---- */

typedef struct {
    lv_obj_t *led;
    uint32_t on_color, off_color;
    int lit;                    /* −1 は未設定 */
} lamp_t;

static void lamp_create(lamp_t *l, lv_obj_t *parent, int cx, int cy, int d, uint32_t on, uint32_t off)
{
    /* 金属の縁と、黒い座 */
    lv_obj_t *rim = box(parent, cx - d / 2 - 8, cy - d / 2 - 8, d + 16, d + 16, 0x15161A, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_color(rim, lv_color_hex(0x6A6E76), 0);
    lv_obj_set_style_border_width(rim, 2, 0);
    l->led = box(parent, cx - d / 2, cy - d / 2, d, d, off, LV_RADIUS_CIRCLE);
    lv_obj_set_style_shadow_color(l->led, lv_color_hex(on), 0);
    lv_obj_set_style_shadow_width(l->led, 26, 0);
    lv_obj_set_style_shadow_spread(l->led, 2, 0);
    lv_obj_set_style_shadow_opa(l->led, LV_OPA_TRANSP, 0);
    l->on_color = on;
    l->off_color = off;
    l->lit = -1;
}

static void lamp_set(lamp_t *l, bool lit)
{
    if ((int)lit == l->lit)
        return;
    lv_obj_set_style_bg_color(l->led, lv_color_hex(lit ? l->on_color : l->off_color), 0);
    lv_obj_set_style_shadow_opa(l->led, lit ? LV_OPA_70 : LV_OPA_TRANSP, 0);
    l->lit = lit;
}

/* ---- 状態 ---- */

static void (*quit_cb)(void);
static char conf_file[700];
static int a4 = A4_DEFAULT;

static digit_t note_digit, octave_digit, freq_digit[5], cents_digit[2], calib_digit[3];
static glyph_t sharp_glyph, sign_glyph;
static lamp_t lamp_flat, lamp_tune, lamp_sharp;
static lv_obj_t *level_led[LEVEL_LEDS];
static int level_lit = -1;
static lv_obj_t *needle;
static lv_point_precise_t needle_pts[2];
static lv_obj_t *status_label;

#define PIVOT_X 336             /* 針の軸（メーターの盤の中の座標。盤の下の外にある） */
#define PIVOT_Y 462
#define SCALE_R 330
#define NEEDLE_R 352

static uint32_t clock_ms;               /* tune_view_step で進める時計 */
static uint32_t last_voice_ms;
static bool voiced;                     /* 表示しているのが音か（false は「音なし」の表示） */
static double hist[3];                  /* 測った周波数の、最後の 3 つ（中央値をとる） */
static int hist_count;
static double target_cents = REST_CENTS;
static double needle_pos = REST_CENTS, needle_vel;
static double needle_drawn = 1e9;
static double level_db = -120.0;        /* 入力のメーター（ゆっくり下がる） */

/* ---- 基準の A4 のファイル：a4=440 ---- */

static void conf_load(void)
{
    if (!conf_file[0])
        return;
    FILE *f = fopen(conf_file, "r");
    if (!f)
        return;
    char line[80];
    while (fgets(line, sizeof line, f))
        if (strncmp(line, "a4=", 3) == 0) {
            int v = atoi(line + 3);
            if (v >= A4_MIN && v <= A4_MAX)
                a4 = v;
        }
    fclose(f);
}

static void conf_save(void)
{
    if (!conf_file[0])
        return;
    FILE *f = fopen(conf_file, "w");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", conf_file);
        return;
    }
    fprintf(f, "a4=%d\n", a4);
    fclose(f);
}

/* ---- 表示を変える ---- */

static void show_calib(void)
{
    char s[8];
    snprintf(s, sizeof s, "%3d", a4);
    for (int i = 0; i < 3; i++)
        digit_set(&calib_digit[i], s[i], false);
}

static void show_silent(void)
{
    digit_set(&note_digit, '-', false);
    digit_set(&octave_digit, ' ', false);
    glyph_set(&sharp_glyph, 0);
    for (int i = 0; i < 5; i++)
        digit_set(&freq_digit[i], '-', false);
    glyph_set(&sign_glyph, 0);
    digit_set(&cents_digit[0], ' ', false);
    digit_set(&cents_digit[1], ' ', false);
    lamp_set(&lamp_flat, false);
    lamp_set(&lamp_tune, false);
    lamp_set(&lamp_sharp, false);
}

static void show_note(double hz)
{
    note_t n = note_from_hz(hz, a4);
    digit_set(&note_digit, n.letter, false);
    digit_set(&octave_digit, n.octave >= 0 && n.octave <= 9 ? (char)('0' + n.octave) : '-', false);
    glyph_set(&sharp_glyph, n.sharp ? 0xF : 0);

    /* 周波数：4 桁と小数 1 桁（上の 0 は消す） */
    long tenths = lround(hz * 10.0);
    if (tenths > 99999)
        tenths = 99999;
    int dig[5] = { (int)(tenths / 10000 % 10), (int)(tenths / 1000 % 10), (int)(tenths / 100 % 10),
                   (int)(tenths / 10 % 10), (int)(tenths % 10) };
    bool lead = true;
    for (int i = 0; i < 5; i++) {
        if (dig[i] != 0 || i >= 3)
            lead = false;
        digit_set(&freq_digit[i], lead ? ' ' : (char)('0' + dig[i]), i == 3);
    }

    /* セント：符号と 2 桁 */
    int c = (int)lround(n.cents);
    if (c > 50) c = 50;
    if (c < -50) c = -50;
    int a = abs(c);
    glyph_set(&sign_glyph, c > 0 ? 3 : c < 0 ? 1 : 0);    /* 1 = 横棒（−）、3 = 横と縦（＋） */
    digit_set(&cents_digit[0], a >= 10 ? (char)('0' + a / 10) : ' ', false);
    digit_set(&cents_digit[1], (char)('0' + a % 10), false);

    lamp_set(&lamp_flat, n.cents < -IN_TUNE);
    lamp_set(&lamp_tune, fabs(n.cents) <= IN_TUNE);
    lamp_set(&lamp_sharp, n.cents > IN_TUNE);
    target_cents = n.cents;
}

static void show_level(void)
{
    /* −60〜0 dBFS を LED 24 個に */
    int n = (int)((level_db + 60.0) / 60.0 * LEVEL_LEDS + 0.5);
    if (n < 0) n = 0;
    if (n > LEVEL_LEDS) n = LEVEL_LEDS;
    if (n == level_lit)
        return;
    for (int i = 0; i < LEVEL_LEDS; i++) {
        bool was = i < level_lit, now = i < n;
        if (level_lit >= 0 && was == now)
            continue;
        uint32_t on = i < 16 ? C_GREEN_ON : i < 21 ? C_YELLOW_ON : C_RED_ON;
        uint32_t off = i < 16 ? C_GREEN_OFF : i < 21 ? C_YELLOW_OFF : C_RED_OFF;
        lv_obj_set_style_bg_color(level_led[i], lv_color_hex(now ? on : off), 0);
    }
    level_lit = n;
}

static void meter_point(double cents, double r, double *x, double *y)
{
    double a = cents / 50.0 * METER_DEG * M_PI / 180.0;
    *x = PIVOT_X + r * sin(a);
    *y = PIVOT_Y - r * cos(a);
}

static void show_needle(void)
{
    if (fabs(needle_pos - needle_drawn) < 0.05)
        return;
    double x, y;
    meter_point(needle_pos, NEEDLE_R, &x, &y);
    needle_pts[1].x = (lv_value_precise_t)x;
    needle_pts[1].y = (lv_value_precise_t)y;
    lv_line_set_points(needle, needle_pts, 2);
    needle_drawn = needle_pos;
}

static void set_a4(int v)
{
    if (v < A4_MIN) v = A4_MIN;
    if (v > A4_MAX) v = A4_MAX;
    if (v == a4)
        return;
    a4 = v;
    show_calib();
    conf_save();
    if (voiced && hist_count > 0)
        show_note(hist[(hist_count - 1) % 3]);
}

/* ---- キーとボタン ---- */

static void on_key(uint32_t key)
{
    switch (key) {
    case KEYS_ESC:
        if (quit_cb)
            quit_cb();
        break;
    case KEYS_LEFT: case ',': case '-': case '_':
        set_a4(a4 - 1);
        break;
    case KEYS_RIGHT: case '.': case '=': case '+':
        set_a4(a4 + 1);
        break;
    case '0':
        set_a4(A4_DEFAULT);
        break;
    default:
        break;
    }
}

static void on_minus(lv_event_t *e) { (void)e; set_a4(a4 - 1); }
static void on_plus(lv_event_t *e) { (void)e; set_a4(a4 + 1); }
static void on_power(lv_event_t *e) { (void)e; if (quit_cb) quit_cb(); }

/* 金属の押しボタン */
static lv_obj_t *metal_button(lv_obj_t *parent, int x, int y, int w, int h, int radius, const char *label,
                              const lv_font_t *font, lv_event_cb_t cb)
{
    lv_obj_t *b = box(parent, x, y, w, h, 0x63666D, radius);
    lv_obj_set_clickable(b, true);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(0x34363B), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2E32), LV_STATE_PRESSED);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(0x4A4D53), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(0x101113), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_outline_color(b, lv_color_hex(0x6E7279), 0);
    lv_obj_set_style_outline_width(b, 1, 0);
    lv_obj_set_style_outline_pad(b, 1, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xE6E8EC), 0);
    lv_label_set_text(l, label);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

/* ---- 作る ---- */

static void build_panel(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_PANEL_TOP), 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(C_PANEL_BOT), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    /* ヘアラインの筋（決まった並びの細い線。描くのは起動のときだけ） */
    uint32_t seed = 12345;
    for (int y = 6; y < SCREEN_H - 4; y += 7) {
        seed = seed * 1103515245u + 12345u;
        int opa = 6 + (int)((seed >> 16) % 10);
        lv_obj_t *line = box(scr, 64, y, SCREEN_W - 128, 1, (seed >> 24) & 1 ? 0xFFFFFF : 0x000000, 0);
        lv_obj_set_style_bg_opa(line, (lv_opa_t)opa, 0);
    }

    /* ラックの耳と、ねじ穴（長い穴） */
    for (int side = 0; side < 2; side++) {
        int x = side ? SCREEN_W - 64 : 0;
        lv_obj_t *ear = box(scr, x, 0, 64, SCREEN_H, C_EAR, 0);
        lv_obj_set_style_bg_grad_color(ear, lv_color_hex(0x2A2B2F), 0);
        lv_obj_set_style_bg_grad_dir(ear, LV_GRAD_DIR_HOR, 0);
        box(scr, side ? x : x + 62, 0, 2, SCREEN_H, 0x0E0E10, 0);
        for (int k = 0; k < 2; k++) {
            int hy = k ? SCREEN_H - 110 : 50;
            lv_obj_t *hole = box(scr, x + 20, hy, 24, 60, C_HOLE, 12);
            lv_obj_set_style_border_color(hole, lv_color_hex(0x5C5F66), 0);
            lv_obj_set_style_border_width(hole, 1, 0);
            /* ねじ（頭と十字） */
            box(scr, x + 21, hy + 19, 22, 22, 0x9A9DA4, LV_RADIUS_CIRCLE);
            box(scr, x + 26, hy + 29, 12, 2, 0x3A3C40, 0);
            box(scr, x + 31, hy + 24, 2, 12, 0x3A3C40, 0);
        }
    }
}

static void build_display(lv_obj_t *scr)
{
    const int X = 96, Y = 40, W = 512, H = 400;
    text(scr, &lv_font_montserrat_14, C_SILK, "NOTE", X + 34, 16);
    text(scr, &lv_font_montserrat_14, C_SILK, "CENTS", X + 350, 16);

    /* 黒いガラスの窓（へこんだ縁） */
    lv_obj_t *bezel = box(scr, X - 6, Y - 6, W + 12, H + 12, 0x101113, 14);
    lv_obj_set_style_border_color(bezel, lv_color_hex(0x5A5D63), 0);
    lv_obj_set_style_border_width(bezel, 1, 0);
    lv_obj_t *win = box(scr, X, Y, W, H, C_GLASS, 8);
    lv_obj_set_style_bg_grad_color(win, lv_color_hex(0x0B1714), 0);
    lv_obj_set_style_bg_grad_dir(win, LV_GRAD_DIR_VER, 0);

    /* 音名（大きな 7 セグメント）、♯、オクターブ。座標は窓の中 */
    digit_create(&note_digit, win, 34, 26, 150, 250, 28, false);
    sharp_glyph.count = 4;
    sharp_glyph.on = -1;
    int sx = 206, sy = 30, ss = 88, st = 14;
    sharp_glyph.part[0] = box(win, sx + ss * 28 / 100, sy, st, ss, C_VFD_GHOST, 4);
    sharp_glyph.part[1] = box(win, sx + ss * 60 / 100, sy, st, ss, C_VFD_GHOST, 4);
    sharp_glyph.part[2] = box(win, sx, sy + ss * 30 / 100, ss, st, C_VFD_GHOST, 4);
    sharp_glyph.part[3] = box(win, sx, sy + ss * 62 / 100, ss, st, C_VFD_GHOST, 4);
    digit_create(&octave_digit, win, 214, 152, 72, 124, 16, false);

    /* セント：符号（横棒 ＋ 縦棒）と 2 桁 */
    int cx = 344, cy = 70;
    sign_glyph.count = 2;
    sign_glyph.on = -1;
    sign_glyph.part[0] = box(win, cx, cy + 40, 40, 10, C_VFD_GHOST, 5);
    sign_glyph.part[1] = box(win, cx + 15, cy + 25, 10, 40, C_VFD_GHOST, 5);
    digit_create(&cents_digit[0], win, cx + 52, cy, 46, 90, 11, false);
    digit_create(&cents_digit[1], win, cx + 110, cy, 46, 90, 11, false);
    text_centered(win, &lv_font_montserrat_14, C_VFD_DIM, "CENT", cx, cy + 104, 156);

    /* 周波数 */
    for (int i = 0; i < 5; i++)
        digit_create(&freq_digit[i], win, 34 + i * 62, 306, 42, 66, 9, true);
    text(win, &lv_font_montserrat_40, C_VFD_DIM, "Hz", 352, 318);

    /* 窓の右下：入力の状態（マイクがないときなど） */
    status_label = text(win, &lv_font_montserrat_14, C_RED_ON, "", 344, 226);
    lv_obj_set_width(status_label, 156);
    lv_label_set_long_mode(status_label, LV_LABEL_LONG_MODE_WRAP);
}

static void build_meter(lv_obj_t *scr)
{
    const int X = 650, Y = 40, W = 700, H = 400;
    text(scr, &lv_font_montserrat_14, C_SILK, "TUNING METER", X + 10, 16);

    /* 枠（黒い縁と、細い金属の線） */
    lv_obj_t *frame = box(scr, X - 6, Y - 6, W + 12, H + 12, 0x0C0C0D, 18);
    lv_obj_set_style_border_color(frame, lv_color_hex(0x8A8D93), 0);
    lv_obj_set_style_border_width(frame, 2, 0);
    lv_obj_t *face = box(scr, X + 14, Y + 14, W - 28, H - 28, C_FACE_TOP, 8);
    lv_obj_set_style_bg_grad_color(face, lv_color_hex(C_FACE_BOT), 0);
    lv_obj_set_style_bg_grad_dir(face, LV_GRAD_DIR_VER, 0);
    /* 子（針・弧）は盤の中だけに描く（LVGL の既定。軸は盤の外にある） */

    /* 目盛りの弧：黒い線、±3 セントの緑、±10 セントより外の赤 */
    struct { double from, to; int r, width; uint32_t color; } arcs[] = {
        { -50, 50, SCALE_R, 3, C_INK },
        { -IN_TUNE, IN_TUNE, SCALE_R - 14, 12, 0x2E9E4A },
        { -50, -10, SCALE_R - 10, 5, 0xC4372B },
        { 10, 50, SCALE_R - 10, 5, 0xC4372B },
    };
    for (unsigned i = 0; i < sizeof arcs / sizeof arcs[0]; i++) {
        lv_obj_t *arc = lv_arc_create(face);
        lv_obj_remove_style_all(arc);
        lv_obj_set_clickable(arc, false);
        int r = arcs[i].r;
        lv_obj_set_size(arc, 2 * r, 2 * r);
        lv_obj_set_pos(arc, PIVOT_X - r, PIVOT_Y - r);
        lv_obj_set_style_arc_width(arc, arcs[i].width, LV_PART_MAIN);
        lv_obj_set_style_arc_color(arc, lv_color_hex(arcs[i].color), LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
        lv_arc_set_bg_angles(arc, (lv_value_precise_t)(270 + arcs[i].from / 50.0 * METER_DEG),
                             (lv_value_precise_t)(270 + arcs[i].to / 50.0 * METER_DEG));
        lv_arc_set_value(arc, lv_arc_get_min_value(arc));
    }

    /* 目盛り：10 セントごとに長く（数字つき）、5 セントごとに中くらい、±5 の中は 1 セントごと */
    static lv_point_precise_t tick_pts[40][2];
    int n = 0;
    for (int c = -50; c <= 50 && n < 40; c++) {
        int len;
        if (c % 10 == 0) len = 26;
        else if (c % 5 == 0) len = 16;
        else if (abs(c) < 5) len = 9;
        else continue;
        double x0, y0, x1, y1;
        meter_point(c, SCALE_R + 1, &x0, &y0);
        meter_point(c, SCALE_R + 1 + len, &x1, &y1);
        tick_pts[n][0].x = (lv_value_precise_t)x0;
        tick_pts[n][0].y = (lv_value_precise_t)y0;
        tick_pts[n][1].x = (lv_value_precise_t)x1;
        tick_pts[n][1].y = (lv_value_precise_t)y1;
        lv_obj_t *t = lv_line_create(face);
        lv_line_set_points(t, tick_pts[n], 2);
        lv_obj_set_style_line_width(t, c % 10 == 0 ? 4 : 2, 0);
        lv_obj_set_style_line_color(t, lv_color_hex(c % 10 == 0 ? C_INK : 0x5A4E38), 0);
        n++;
        if (c % 10 == 0) {
            char s[8];
            snprintf(s, sizeof s, c > 0 ? "+%d" : "%d", c);
            double lx, ly;
            meter_point(c, SCALE_R + 50, &lx, &ly);
            text_centered(face, c == 0 ? &lv_font_montserrat_28 : &lv_font_montserrat_20, C_INK, s,
                          (int)lx - 40, (int)ly - (c == 0 ? 17 : 12), 80);
        }
    }

    /* 盤の字 */
    text_centered(face, &lv_font_montserrat_20, C_INK, "CENTS", PIVOT_X - 100, 214, 200);
    text(face, &lv_font_montserrat_28, 0x8E2A20, LV_SYMBOL_LEFT " FLAT", 34, 256);
    text(face, &lv_font_montserrat_28, 0x8E2A20, "SHARP " LV_SYMBOL_RIGHT, W - 28 - 34 - 140, 256);
    lv_obj_t *sharp = lv_obj_get_child(face, -1);
    lv_obj_set_width(sharp, 140);
    lv_obj_set_style_text_align(sharp, LV_TEXT_ALIGN_RIGHT, 0);

    /* 針（軸は盤の下の外。根もとは下の覆いに隠れる） */
    needle = lv_line_create(face);
    needle_pts[0].x = PIVOT_X;
    needle_pts[0].y = PIVOT_Y;
    needle_pts[1].x = PIVOT_X;
    needle_pts[1].y = PIVOT_Y - NEEDLE_R;
    lv_line_set_points(needle, needle_pts, 2);
    lv_obj_set_style_line_width(needle, 4, 0);
    lv_obj_set_style_line_color(needle, lv_color_hex(C_NEEDLE), 0);
    lv_obj_set_style_line_rounded(needle, true, 0);

    /* 下の覆い（針の根もと） */
    lv_obj_t *cover = box(face, PIVOT_X - 170, 300, 340, 120, 0x17181B, 60);
    lv_obj_set_style_bg_grad_color(cover, lv_color_hex(0x2C2E33), 0);
    lv_obj_set_style_bg_grad_dir(cover, LV_GRAD_DIR_VER, 0);
    text_centered(cover, &lv_font_montserrat_14, C_SILK, "CHROMATIC  A4 REF", 0, 16, 340);
}

static void build_controls(lv_obj_t *scr)
{
    const int X = 1392;
    text(scr, &lv_font_montserrat_40, 0xECEEF1, "SKJAR", X, 22);
    text(scr, &lv_font_montserrat_14, C_SILK, "CHROMATIC TUNER", X + 2, 70);
    text(scr, &lv_font_montserrat_20, C_SILK_DIM, "CT-1", X + 362, 36);
    box(scr, X, 96, 448, 2, 0x0E0E10, 0);
    box(scr, X, 98, 448, 1, 0x5C5F66, 0);

    /* ランプ */
    lamp_create(&lamp_flat, scr, X + 60, 152, 34, C_RED_ON, C_RED_OFF);
    lamp_create(&lamp_tune, scr, X + 224, 152, 44, C_GREEN_ON, C_GREEN_OFF);
    lamp_create(&lamp_sharp, scr, X + 388, 152, 34, C_RED_ON, C_RED_OFF);
    text_centered(scr, &lv_font_montserrat_14, C_SILK, LV_SYMBOL_LEFT " FLAT", X, 190, 120);
    text_centered(scr, &lv_font_montserrat_14, C_SILK, "IN TUNE", X + 164, 190, 120);
    text_centered(scr, &lv_font_montserrat_14, C_SILK, "SHARP " LV_SYMBOL_RIGHT, X + 328, 190, 120);

    /* 基準の A4 */
    text(scr, &lv_font_montserrat_14, C_SILK, "CALIBRATION  A4", X, 226);
    metal_button(scr, X, 250, 76, 76, 10, LV_SYMBOL_MINUS, &lv_font_montserrat_28, on_minus);
    lv_obj_t *cw = box(scr, X + 96, 250, 236, 76, C_GLASS, 6);
    lv_obj_set_style_border_color(cw, lv_color_hex(0x5A5D63), 0);
    lv_obj_set_style_border_width(cw, 1, 0);
    for (int i = 0; i < 3; i++)
        digit_create(&calib_digit[i], cw, 22 + i * 50, 12, 34, 52, 8, false);
    text(cw, &lv_font_montserrat_28, C_VFD_DIM, "Hz", 172, 22);
    metal_button(scr, X + 352, 250, 76, 76, 10, LV_SYMBOL_PLUS, &lv_font_montserrat_28, on_plus);

    /* 入力のレベル */
    text(scr, &lv_font_montserrat_14, C_SILK, "INPUT", X, 350);
    text(scr, &lv_font_montserrat_14, C_SILK_DIM, "-60", X + 50, 350);
    text(scr, &lv_font_montserrat_14, C_SILK_DIM, "0 dB", X + 304, 350);
    for (int i = 0; i < LEVEL_LEDS; i++) {
        uint32_t off = i < 16 ? C_GREEN_OFF : i < 21 ? C_YELLOW_OFF : C_RED_OFF;
        level_led[i] = box(scr, X + i * 14, 374, 10, 36, off, 2);
    }

    /* 電源（終わる） */
    metal_button(scr, X + 368, 350, 72, 72, LV_RADIUS_CIRCLE, LV_SYMBOL_POWER, &lv_font_montserrat_28, on_power);
    text_centered(scr, &lv_font_montserrat_14, C_SILK_DIM, "POWER", X + 364, 428, 80);
    text(scr, &lv_font_montserrat_14, C_SILK_DIM, "KEYS  , .  A4    ESC  OFF", X, 428);
}

void tune_view_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void))
{
    quit_cb = quit;
    if (conf_path) {
        snprintf(conf_file, sizeof conf_file, "%s", conf_path);
        conf_load();
    }
    build_panel(screen);
    build_display(screen);
    build_meter(screen);
    build_controls(screen);
    show_calib();
    show_silent();
    show_level();
    needle_pos = target_cents = REST_CENTS;
    show_needle();

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_enable(true);
}

void tune_view_feed(const pitch_result_t *r)
{
    /* 入力のメーターは、上がるときはすぐ、下がるときはゆっくり（tune_view_step） */
    if (r->level_db > level_db)
        level_db = r->level_db;

    if (!r->voiced || r->clarity < MIN_CLARITY)
        return;
    /* 前の音から半音より大きく離れたら、たまった値を捨てる（音を替えたときに中央値で遅れないように） */
    if (hist_count > 0 && fabs(12.0 * log2(r->hz / hist[(hist_count - 1) % 3])) > 0.6)
        hist_count = 0;
    hist[hist_count % 3] = r->hz;
    hist_count++;
    double hz = r->hz;
    if (hist_count >= 3) {
        double a = hist[0], b = hist[1], c = hist[2];
        hz = a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b));
    }
    voiced = true;
    last_voice_ms = clock_ms;
    show_note(hz);
}

void tune_view_step(uint32_t dt_ms)
{
    clock_ms += dt_ms;
    if (voiced && clock_ms - last_voice_ms > HOLD_MS) {
        voiced = false;
        hist_count = 0;
        show_silent();
        target_cents = REST_CENTS;
    }

    /* 針：ばねと、少し弱めの制動（アナログのメーターらしく、少しだけ行き過ぎて戻る） */
    const double k = 140.0, damp = 2.0 * sqrt(k) * 0.72;
    uint32_t left = dt_ms > 200 ? 200 : dt_ms;
    while (left > 0) {
        uint32_t h = left > 4 ? 4 : left;
        double s = h / 1000.0;
        double acc = k * (target_cents - needle_pos) - damp * needle_vel;
        needle_vel += acc * s;
        needle_pos += needle_vel * s;
        if (needle_pos < REST_CENTS) {          /* 左の止めに当たる */
            needle_pos = REST_CENTS;
            if (needle_vel < 0) needle_vel = 0;
        }
        if (needle_pos > -REST_CENTS) {
            needle_pos = -REST_CENTS;
            if (needle_vel > 0) needle_vel = 0;
        }
        left -= h;
    }
    show_needle();

    /* 入力のメーター：1 秒に 30 dB 下がる */
    level_db -= 30.0 * dt_ms / 1000.0;
    if (level_db < -120.0)
        level_db = -120.0;
    show_level();
}

void tune_view_poll(void)
{
    keys_source_poll();
}

void tune_view_set_status(const char *s)
{
    lv_label_set_text(status_label, s ? s : "");
}

int tune_view_a4(void)
{
    return a4;
}
