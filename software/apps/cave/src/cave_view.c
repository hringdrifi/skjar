/*
 * skjar-cave の画面。1920 × 480 の横長：夜明けの色の空間に、影絵の岩と、光るリボン。
 *
 * 輪郭を滑らかにするため、洞窟とリボンは LVGL の部品を使わず、描く先のメモリに 1 画素ずつ書く（field_draw_cb）。
 * 洞窟は画面いっぱいに流れるが、CM0 はソフトウェアで描くので、毎コマ全部は描き直さない。空間と岩の濃淡は画面に
 * 固定（高さだけで決まる）なので、変わるのは岩の縁のまわりだけ。画面を横に CHUNKS 個に分け、それぞれの縁の
 * 高さの範囲と、リボン・障害物のところだけを描き直す（redraw_moved）。LVGL が覚えておける範囲は
 * 32 個（LV_INV_BUF_SIZE）で、あふれると全画面になるので、分けすぎない。
 *
 * キー：Space か W（か、画面に触れる）を押している間は上がる。止まっているときは始める。Enter でも始める。
 */
#include "cave_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cave.h"
#include "keys_source.h"

#define CHUNKS          10
#define CHUNK_W         (CAVE_SCREEN_W / CHUNKS)
#define RIM             16      /* 岩の縁の光が届く深さ */
#define EDGE_MARGIN     22      /* 縁のまわりで描き直す幅（斜面では光が縦に伸びるので、RIM より広く） */
#define TRAIL_LEN       400     /* リボンの長さ（px） */
#define HEAD_GLOW       20      /* リボンの先の光の半径 */
#define RESTART_MS      450     /* 当たってから、これだけたつまではやり直さない */
#define BURST_MS        700     /* 当たったときの円が広がる時間 */
#define BURST_R         110

/* 色。目立たせるのはリボンだけ */
#define C_SPACE_TOP     0x1B2148
#define C_SPACE_MID     0x4A3D70
#define C_SPACE_BOTTOM  0xA8607A
#define C_ROCK_FAR      0x05070F    /* 画面の上下の端の岩 */
#define C_ROCK_NEAR     0x11142A    /* 真ん中に近い岩 */
#define C_RIM           0xB9A6E0
#define C_RIBBON        0xFFE3A8
#define C_RIBBON_TAIL   0xFF7A59
#define C_TEXT          0xF4EFFA
#define C_TEXT_DIM      0xB5AECB

static cave_t game;
static lv_obj_t *field, *score_label, *best_label, *title_label, *hint_label;
static void (*quit_cb)(void);
static char conf_file[700];
static int saved_hiscore;
static uint32_t last_tick, over_at;
static int drawn_dist;          /* 前に描いたときの dist */
static bool touching, was_held;
static int burst = -1;          /* 円の広がり（0〜BURST_MS）。-1 なら出さない */

/* ---- 最高点のファイル：best=123 ---- */

static int conf_load(void)
{
    FILE *f = conf_file[0] ? fopen(conf_file, "r") : NULL;
    if (!f)
        return 0;
    char line[80];
    int best = 0;
    while (fgets(line, sizeof line, f))
        if (strncmp(line, "best=", 5) == 0)
            best = atoi(line + 5);
    fclose(f);
    return best > 0 && best < 10000000 ? best : 0;
}

static void conf_save(int best)
{
    if (!conf_file[0])
        return;
    FILE *f = fopen(conf_file, "w");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", conf_file);
        return;
    }
    fprintf(f, "best=%d\n", best);
    fclose(f);
}

/* ---- 描く ---- */

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* a から b へ、t（0〜256）だけ混ぜる */
static uint32_t mix(uint32_t a, uint32_t b, int t)
{
    uint32_t rb = ((a & 0xFF00FF) * (uint32_t)(256 - t) + (b & 0xFF00FF) * (uint32_t)t) >> 8;
    uint32_t g = ((a & 0x00FF00) * (uint32_t)(256 - t) + (b & 0x00FF00) * (uint32_t)t) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}

static uint32_t space_color[CAVE_SCREEN_H], rock_color[CAVE_SCREEN_H];
static uint8_t rim_alpha[RIM * 8];      /* 縁からの深さ（1/8 px 刻み）ごとの、光の濃さ */

static void make_tables(void)
{
    for (int y = 0; y < CAVE_SCREEN_H; y++) {
        int half = CAVE_SCREEN_H / 2, from_mid = abs(y - half);
        space_color[y] = y < half ? mix(C_SPACE_TOP, C_SPACE_MID, y * 256 / half)
                                  : mix(C_SPACE_MID, C_SPACE_BOTTOM, (y - half) * 256 / half);
        rock_color[y] = mix(C_ROCK_NEAR, C_ROCK_FAR, from_mid * 256 / half);
    }
    for (int i = 0; i < RIM * 8; i++) {
        float d = i / 8.0f, fade = 1 - d / RIM;
        rim_alpha[i] = (uint8_t)(255 * (0.75f * clamp01(2.5f - d) + 0.25f * fade * fade * clamp01(d - 1.5f)));
    }
}

/* 描く先。実機のフレームバッファは 16 ビットのこともある */
typedef struct {
    uint8_t *data;              /* 画面の (0, 0) に当たる場所ではなく、area の左上 */
    uint32_t stride;
    lv_area_t area, clip;
    bool rgb565;
} target_t;

static void put(const target_t *t, int x, int y, uint32_t c)
{
    uint8_t *row = t->data + (size_t)(y - t->area.y1) * t->stride;
    if (t->rgb565)
        ((uint16_t *)row)[x - t->area.x1] = (uint16_t)((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F));
    else
        ((uint32_t *)row)[x - t->area.x1] = 0xFF000000u | c;
}

static void blend(const target_t *t, int x, int y, uint32_t c, float alpha)
{
    int a = (int)(clamp01(alpha) * 256);
    if (a == 0)
        return;
    const uint8_t *row = t->data + (size_t)(y - t->area.y1) * t->stride;
    uint32_t old;
    if (t->rgb565) {
        uint32_t v = ((const uint16_t *)row)[x - t->area.x1];
        old = (v & 0xF800) << 8 | (v & 0x07E0) << 5 | (v & 0x001F) << 3;
    } else {
        old = ((const uint32_t *)row)[x - t->area.x1] & 0xFFFFFF;
    }
    put(t, x, y, mix(old, c, a));
}

/* 縁からの距離 d（1/8 px。空間の側が正）の色 */
static uint32_t shade(int y, int d)
{
    if (d >= 4)
        return space_color[y];
    if (d <= -RIM * 8 + 4)
        return rock_color[y];
    int depth = d < 0 ? -d : 0;
    uint32_t rock = mix(rock_color[y], C_RIM, rim_alpha[depth]);
    return d <= -4 ? rock : mix(rock, space_color[y], (d + 4) * 32);
}

static void draw_cave(const target_t *t, int dist)
{
    static int top[CAVE_SCREEN_W], bottom[CAVE_SCREEN_W], ts[CAVE_SCREEN_W], bs[CAVE_SCREEN_W];
    for (int x = t->clip.x1; x <= t->clip.x2; x++) {
        float wx = (float)(dist + x), a = cave_top(&game, wx), b = cave_bottom(&game, wx);
        /* 斜面では、縦の距離を縁に垂直な距離に直す（線の太さをそろえる） */
        float da = (cave_top(&game, wx + 8) - cave_top(&game, wx - 8)) / 16;
        float db = (cave_bottom(&game, wx + 8) - cave_bottom(&game, wx - 8)) / 16;
        top[x] = (int)(a * 8);
        bottom[x] = (int)(b * 8);
        ts[x] = (int)(256 / sqrtf(1 + da * da));
        bs[x] = (int)(256 / sqrtf(1 + db * db));
    }
    for (int y = t->clip.y1; y <= t->clip.y2; y++)
        for (int x = t->clip.x1; x <= t->clip.x2; x++) {
            int dt = (y * 8 + 4 - top[x]) * ts[x] / 256, db = (bottom[x] - y * 8 - 4) * bs[x] / 256;
            put(t, x, y, shade(y, imin(dt, db)));
        }
}

/* 障害物：角の丸い岩 */
static void draw_block(const target_t *t, const cave_block_t *b, int dist)
{
    const float r = 10;
    int bx = b->x - dist;
    float cx = bx + b->w / 2.0f, cy = b->y + b->h / 2.0f;
    for (int y = imax(t->clip.y1, b->y); y <= imin(t->clip.y2, b->y + b->h - 1); y++)
        for (int x = imax(t->clip.x1, bx); x <= imin(t->clip.x2, bx + b->w - 1); x++) {
            float qx = fabsf(x + 0.5f - cx) - b->w / 2.0f + r, qy = fabsf(y + 0.5f - cy) - b->h / 2.0f + r;
            float d = qx > 0 && qy > 0 ? sqrtf(qx * qx + qy * qy) - r : fmaxf(qx, qy) - r;
            if (d < 0.5f)
                put(t, x, y, shade(y, (int)(d * 8)));
        }
}

/* 画面の x でのリボンの高さ */
static float ribbon_y(int x, int dist)
{
    float u = (float)(dist + x) / CAVE_TRAIL_STEP;
    int p = (int)u;
    if (p >= game.trail_head) {
        float y = cave_trail_y(&game, game.trail_head);
        float span = (float)(dist + CAVE_SHIP_X) / CAVE_TRAIL_STEP - game.trail_head;
        return span < 0.01f ? game.y : y + (game.y - y) * clamp01((u - game.trail_head) / span);
    }
    float a = cave_trail_y(&game, p);
    return a + (cave_trail_y(&game, p + 1) - a) * (u - p);
}

static void draw_ribbon(const target_t *t, int dist)
{
    int x0 = CAVE_SHIP_X - TRAIL_LEN;
    for (int x = imax(t->clip.x1, x0); x <= imin(t->clip.x2, CAVE_SHIP_X); x++) {
        float k = (float)(x - x0) / TRAIL_LEN;                  /* 尾が 0、先が 1 */
        float y = ribbon_y(x, dist), slope = y - ribbon_y(x - 1, dist);
        float half = (0.6f + 3.0f * k) * sqrtf(1 + slope * slope);
        uint32_t color = mix(C_RIBBON_TAIL, C_RIBBON, (int)(k * 256));
        for (int py = imax(t->clip.y1, (int)(y - half - 8)); py <= imin(t->clip.y2, (int)(y + half + 8)); py++) {
            float d = fabsf(py + 0.5f - y) - half;
            float glow = clamp01(1 - d / 7);
            blend(t, x, py, color, d < 0.5f ? clamp01(0.5f - d) * fminf(1, k * 1.6f) + 0.2f * k : 0.2f * k * glow * glow);
        }
    }
    /* 先の光 */
    for (int y = imax(t->clip.y1, (int)game.y - HEAD_GLOW); y <= imin(t->clip.y2, (int)game.y + HEAD_GLOW); y++)
        for (int x = imax(t->clip.x1, CAVE_SHIP_X - HEAD_GLOW); x <= imin(t->clip.x2, CAVE_SHIP_X + HEAD_GLOW); x++) {
            float dx = x + 0.5f - CAVE_SHIP_X, dy = y + 0.5f - game.y, d = sqrtf(dx * dx + dy * dy);
            float glow = clamp01(1 - d / (HEAD_GLOW - 1));
            blend(t, x, y, d < 7 ? 0xFFFFFF : C_RIBBON, clamp01(6.5f - d) + 0.45f * glow * glow);
        }
}

/* 当たったところから広がって消える光の輪 */
static void draw_burst(const target_t *t)
{
    float k = (float)burst / BURST_MS, ease = 1 - (1 - k) * (1 - k), r = ease * (BURST_R - 8);
    for (int y = imax(t->clip.y1, (int)game.y - BURST_R); y <= imin(t->clip.y2, (int)game.y + BURST_R); y++)
        for (int x = imax(t->clip.x1, CAVE_SHIP_X - BURST_R); x <= imin(t->clip.x2, CAVE_SHIP_X + BURST_R); x++) {
            float dx = x + 0.5f - CAVE_SHIP_X, dy = y + 0.5f - game.y, d = sqrtf(dx * dx + dy * dy);
            float ring = clamp01(3.5f - fabsf(d - r)), inside = d < r ? 0.35f * d / r : 0;
            blend(t, x, y, C_RIBBON_TAIL, (1 - k) * fmaxf(ring, inside));
        }
}

static void field_draw_cb(lv_event_t *e)
{
    lv_event_stop_processing(e);        /* 標準の背景の塗りつぶしをさせない */
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_buf_t *buf = layer->draw_buf;
    lv_color_format_t cf = buf ? (lv_color_format_t)buf->header.cf : LV_COLOR_FORMAT_UNKNOWN;
    if (cf != LV_COLOR_FORMAT_XRGB8888 && cf != LV_COLOR_FORMAT_ARGB8888 && cf != LV_COLOR_FORMAT_RGB565)
        return;
    target_t t = { buf->data, buf->header.stride, layer->buf_area, layer->_clip_area, cf == LV_COLOR_FORMAT_RGB565 };
    t.clip.x1 = imax(0, imax(t.clip.x1, t.area.x1));
    t.clip.y1 = imax(0, imax(t.clip.y1, t.area.y1));
    t.clip.x2 = imin(CAVE_SCREEN_W - 1, imin(t.clip.x2, t.area.x2));
    t.clip.y2 = imin(CAVE_SCREEN_H - 1, imin(t.clip.y2, t.area.y2));

    int dist = (int)game.dist;
    draw_cave(&t, dist);
    for (int i = 0; i < CAVE_MAX_BLOCKS; i++)
        if (game.block[i].used)
            draw_block(&t, &game.block[i], dist);
    draw_ribbon(&t, dist);
    if (burst >= 0)
        draw_burst(&t);
}

static void redraw(int x1, int y1, int x2, int y2)
{
    lv_area_t a = { imax(0, x1), imax(0, y1), imin(CAVE_SCREEN_W - 1, x2), imin(CAVE_SCREEN_H - 1, y2) };
    if (a.x1 <= a.x2 && a.y1 <= a.y2)
        lv_obj_invalidate_area(field, &a);
}

/* 前のコマから動いたところだけ描き直す。前のコマの絵は、いまより dx だけ右にあった */
static void redraw_moved(void)
{
    int dist = (int)game.dist, dx = dist - drawn_dist;
    drawn_dist = dist;
    for (int i = 0; i < CHUNKS; i++) {
        int x = i * CHUNK_W;
        float t0 = CAVE_SCREEN_H, t1 = 0, b0 = CAVE_SCREEN_H, b1 = 0;
        for (int wx = dist + x - dx - CAVE_COL_W; wx <= dist + x + CHUNK_W + CAVE_COL_W; wx += CAVE_COL_W / 2) {
            float t = cave_top(&game, (float)wx), b = cave_bottom(&game, (float)wx);
            t0 = fminf(t0, t); t1 = fmaxf(t1, t);
            b0 = fminf(b0, b); b1 = fmaxf(b1, b);
        }
        redraw(x, (int)t0 - EDGE_MARGIN, x + CHUNK_W - 1, (int)t1 + 3);
        redraw(x, (int)b0 - 3, x + CHUNK_W - 1, (int)b1 + EDGE_MARGIN);
    }
    for (int i = 0; i < CAVE_MAX_BLOCKS; i++) {
        const cave_block_t *b = &game.block[i];
        if (b->used)
            redraw(b->x - dist, b->y, b->x - dist + b->w + dx, b->y + b->h);
    }
    int y0 = (int)game.y, y1 = y0;
    for (int k = 0; k < CAVE_TRAIL; k++) {
        int y = (int)cave_trail_y(&game, game.trail_head - k);
        y0 = imin(y0, y);
        y1 = imax(y1, y);
    }
    redraw(CAVE_SHIP_X - TRAIL_LEN - 1, y0 - HEAD_GLOW - 2, CAVE_SHIP_X + HEAD_GLOW + 1, y1 + HEAD_GLOW + 2);
}

static void update_labels(void)
{
    static int shown_score = -1, shown_hi = -1;
    static int shown_phase = -1;
    int score = cave_score(&game);
    if (score != shown_score || game.hiscore != shown_hi) {
        shown_score = score;
        shown_hi = game.hiscore;
        lv_label_set_text_fmt(score_label, "%d", score);
        lv_label_set_text_fmt(best_label, "BEST %d", game.hiscore);
    }
    if ((int)game.phase == shown_phase)
        return;
    shown_phase = game.phase;
    bool show = game.phase != CAVE_PLAYING;
    lv_obj_set_hidden(title_label, !show);
    lv_obj_set_hidden(hint_label, !show);
    if (show) {
        lv_label_set_text(title_label, game.phase == CAVE_READY ? "CAVE" : "GAME OVER");
        lv_label_set_text(hint_label, game.phase == CAVE_READY
                          ? "Hold Space or touch to rise, release to fall"
                          : "Press Space or touch to try again");
    }
}

/* ---- 進める ---- */

static void start(void)
{
    if (game.phase == CAVE_PLAYING || (game.phase == CAVE_OVER && lv_tick_elaps(over_at) < RESTART_MS))
        return;
    cave_start(&game);
    burst = -1;
    drawn_dist = 0;
    lv_obj_invalidate(field);
}

static void advance(uint32_t dt, bool held)
{
    if (game.phase == CAVE_PLAYING) {
        cave_update(&game, dt, held);
        redraw_moved();
        if (game.phase == CAVE_OVER) {
            over_at = lv_tick_get();
            burst = 0;
            if (game.hiscore > saved_hiscore) {
                saved_hiscore = game.hiscore;
                conf_save(saved_hiscore);
            }
        }
    } else if (burst >= 0) {
        burst += (int)dt;
        if (burst > BURST_MS)
            burst = -1;
        redraw(CAVE_SHIP_X - BURST_R - 2, (int)game.y - BURST_R - 2, CAVE_SHIP_X + BURST_R + 2, (int)game.y + BURST_R + 2);
    }
    update_labels();
}

static void on_key(uint32_t key)
{
    /* Space と W は、押している間を知りたいので keys_source_held で読む */
    if (key == KEYS_ESC && quit_cb)
        quit_cb();
    else if (key == KEYS_ENTER)
        start();
}

void cave_view_poll(void)
{
    keys_source_poll();
    bool held = touching || keys_source_held(" w") != 0;
    /* 押した瞬間だけ始める（当たったときに押し続けていたキーでは始まらない） */
    if (held && !was_held)
        start();
    was_held = held;
    uint32_t now = lv_tick_get();
    advance(now - last_tick, held);
    last_tick = now;
}

void cave_view_demo(uint32_t ms, bool crash)
{
    cave_start(&game);
    for (uint32_t t = 0; t < ms; t += 16)
        advance(16, cave_autopilot(&game));
    for (int i = 0; crash && i < 10000 && game.phase == CAVE_PLAYING; i += 16)
        advance(16, false);
    if (crash)
        advance(BURST_MS * 3 / 4, false);
}

static void touch_cb(lv_event_t *e)
{
    touching = lv_event_get_code(e) == LV_EVENT_PRESSED;
}

static void quit_button_cb(lv_event_t *e)
{
    (void)e;
    if (quit_cb)
        quit_cb();
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

void cave_view_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void))
{
    quit_cb = quit;
    if (conf_path)
        snprintf(conf_file, sizeof conf_file, "%s", conf_path);
    saved_hiscore = conf_load();
    cave_init(&game, lv_tick_get() * 2654435761u + 12345u, saved_hiscore);

    make_tables();

    lv_obj_set_scrollable(screen, false);

    field = lv_obj_create(screen);
    lv_obj_remove_style_all(field);
    lv_obj_set_size(field, CAVE_SCREEN_W, CAVE_SCREEN_H);
    lv_obj_set_scrollable(field, false);
    /* LVGL は別のスレッドで塗るので、下の画面や自分の背景を塗らせると、field_draw_cb が直接書いた絵を消すことが
     * ある。不透明にして下を描かせず、自分の背景は、標準の描画より先に呼ばれて（PREPROCESS）止める */
    lv_obj_set_style_bg_opa(field, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(field, field_draw_cb, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), NULL);
    lv_obj_add_event_cb(field, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(field, touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(field, touch_cb, LV_EVENT_PRESS_LOST, NULL);

    /* 点は最高点の左。桁が増えても動かないよう、幅を決めて右にそろえる */
    score_label = make_label(screen, &lv_font_montserrat_28, C_TEXT);
    lv_obj_set_width(score_label, 110);
    lv_obj_set_style_text_align(score_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(score_label, LV_ALIGN_TOP_RIGHT, -36, 4);
    best_label = make_label(screen, &lv_font_montserrat_14, C_TEXT_DIM);
    lv_obj_set_width(best_label, 160);
    lv_obj_set_style_text_align(best_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(best_label, LV_ALIGN_TOP_RIGHT, -150, 15);
    title_label = make_label(screen, &lv_font_montserrat_40, C_TEXT);
    lv_obj_set_style_text_letter_space(title_label, 10, 0);
    lv_obj_align(title_label, LV_ALIGN_CENTER, 0, -30);
    hint_label = make_label(screen, &lv_font_montserrat_20, C_TEXT_DIM);
    lv_obj_align(hint_label, LV_ALIGN_CENTER, 0, 28);

    /* 終わるボタン（左上）。物理キーの Esc を知らなくても、タッチで終われるように */
    lv_obj_t *quit_btn = lv_button_create(screen);
    lv_obj_set_size(quit_btn, 60, 60);
    lv_obj_align(quit_btn, LV_ALIGN_TOP_LEFT, 10, 10);
    lv_obj_set_style_radius(quit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(quit_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_width(quit_btn, 0, 0);
    lv_obj_add_event_cb(quit_btn, quit_button_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *quit_x = lv_label_create(quit_btn);
    lv_obj_set_style_text_font(quit_x, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(quit_x, lv_color_hex(C_TEXT_DIM), 0);
    lv_label_set_text(quit_x, LV_SYMBOL_CLOSE);
    lv_obj_center(quit_x);

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_enable(true);
    last_tick = lv_tick_get();
    update_labels();
}
