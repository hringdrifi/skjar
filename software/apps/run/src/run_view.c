/*
 * skjar-run の画面。1920 × 480 の横長：空、遠くの雪山、黒い砂浜。パフィンが左で走り、岩とカモメが右から来る。
 *
 * 絵はどれも 1 ドット = 5 px のドット絵で、起動のときに文字の表（下の puffin_* など）からメモリに描く
 * （画像のファイルを持たない）。描き直しを小さくするため、動くもの（パフィン、障害物、雲、砂の粒）は
 * 小さい画像の部品を動かすだけにして、山と空は動かさない（CM0 はソフトウェアで描くので）。
 *
 * キー：Space か W で跳ぶ（止まっているときは始める）、S でかがむ（空中なら急いで降りる）、
 *       Enter で始める・やり直す、Esc で終わる。SKJÁR のキーボードは ↑ ↓ が別のレイヤーにしかないので、
 *       1 つのキーで押せる W・S を使う（↑ ↓ も同じに効く）。
 */
#include "run_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "keys_source.h"
#include "runner.h"

#define SCREEN_W    1920
#define SCREEN_H    480
#define GROUND_Y    400     /* 地面の上の端（画面の上から） */
#define DOT         5       /* ドット絵の 1 ドットの大きさ */
#define PEBBLES     28
#define CLOUDS      4
#define RESTART_MS  450     /* 当たってから、これだけたつまではやり直さない（打ち続けていたキーで始まらないように） */
#define RESTART_QUIET_MS 300   /* やり直すキーの前に、Space・W・↑・Enter がこれだけ届かない間が要る（start() の説明） */

/* ---- 色 ---- */

static uint32_t palette(char c)
{
    switch (c) {
    case 'k': return 0xFF1B1D24;    /* パフィンの黒 */
    case 'g': return 0xFFE4E7EA;    /* パフィンの顔 */
    case 'w': return 0xFFF8F8F6;    /* 白 */
    case 'e': return 0xFF111111;    /* 目 */
    case 'X': return 0xFFD23A2A;    /* 当たったときの目 */
    case 'o': return 0xFFF26B1D;    /* くちばし、足 */
    case 'r': return 0xFFD23A2A;    /* くちばしの赤 */
    case 'y': return 0xFFF2C230;    /* くちばしの付け根、カモメのくちばし */
    case 'G': return 0xFF6B7480;    /* カモメの輪郭 */
    case 'l': return 0xFFB8C0C8;    /* カモメの翼 */
    case 'b': return 0xFF30343E;    /* 玄武岩 */
    case 'h': return 0xFF4A5060;    /* 玄武岩の明るい面 */
    case 'c': return 0xFF646C7C;    /* 玄武岩の上の面 */
    case 'm': return 0xFF5D7A3A;    /* 苔 */
    case 'n': return 0xFF4A6530;    /* 苔の影 */
    case 'C': return 0xFFFFFFFF;    /* 雲 */
    case 'D': return 0xFFE2EBF2;    /* 雲の影 */
    default:  return 0x00000000;    /* 透明 */
    }
}

/* ---- ドット絵 ---- */

static const char *const puffin_run_a[] = {
    "......kkkkk.......",
    ".....kggggggk.....",
    "....kgggggegkyo...",
    "....kgggggggkyoor.",
    "....kggggggkkyoorr",
    ".....kgggggkkyoor.",
    ".....kkkkkkkkoo...",
    "....kkkkkwwwk.....",
    "...kkkkkwwwwwk....",
    "..kkkkkkwwwwwk....",
    ".kkkkkkkwwwwwk....",
    "kkkkkkkkwwwwwk....",
    ".kkkkkkkwwwwwk....",
    "..kkkkkkkwwwk.....",
    "....kkkkkkkk......",
    ".....oo...oo......",
    "....oo.....oo.....",
    NULL,
};

/* 足のところ（下の 2 行）だけ違う */
static const char *const puffin_feet_b[] = { "......oo.oo.......", ".......oo.oo......" };
static const char *const puffin_feet_jump[] = { "....ooo..ooo......", ".................." };

static const char *const puffin_duck_a[] = {
    "...............kkkk...",
    "..........kkkkkggggk..",
    "....kkkkkkkkkkgggegkyo",
    "..kkkkkkkkkkkkggggkyor",
    "kkkkkkkkkkkkkkkgggkyor",
    ".kkkkkwwwwwwwwwkkkk...",
    "..kkkwwwwwwwwwwk......",
    "....kkkkkkkkkkk.......",
    ".......oo...oo........",
    "......oo.....oo.......",
    NULL,
};
static const char *const puffin_duck_feet_b[] = { "........oo.oo.........", ".........oo.oo........" };

static const char *const gull_up[] = {
    ".......GG.......",
    "......GllG......",
    "......GlllG.....",
    ".....GlwwlG.....",
    "..GGGwwwwwwwGG..",
    ".eGwwwwwwwwwwwGG",
    "yyGwwwwwwwwwwG..",
    "..GGwwwwwwwGG...",
    "....GGGGGGG.....",
    "................",
    NULL,
};

static const char *const gull_down[] = {
    "................",
    "................",
    "................",
    "................",
    "..GGGwwwwwwwGG..",
    ".eGwwwwwwwwwwwGG",
    "yyGwwwwlllwwwG..",
    "..GGwwGlllGGG...",
    "......GllG......",
    ".......GG.......",
    NULL,
};

static const char *const cloud_rows[] = {
    ".........CCCC...........",
    ".....CCCCCCCCCC.CCCC....",
    "...CCCCCCCCCCCCCCCCCCC..",
    ".CCCCCCCCCCCCCCCCCCCCCC.",
    "CCCCCCCCCCCCCCCCCCCCCCCC",
    "..DDDDDDDDDDDDDDDDDDDD..",
    NULL,
};

/* rows（NULL で終わる）を 1 ドット = DOT px で描く。override があれば、下から n 行をそれに替える */
static lv_draw_buf_t *make_sprite(const char *const *rows, const char *const *override, int n_override)
{
    int h = 0, w = 0;
    while (rows[h]) {
        int len = (int)strlen(rows[h]);
        if (len > w)
            w = len;
        h++;
    }
    lv_draw_buf_t *buf = lv_draw_buf_create(w * DOT, h * DOT, LV_COLOR_FORMAT_ARGB8888, 0);
    if (!buf) {
        fprintf(stderr, "out of memory for a sprite\n");
        exit(1);
    }
    for (int y = 0; y < h * DOT; y++) {
        int ry = y / DOT;
        const char *row = rows[ry];
        if (override && ry >= h - n_override)
            row = override[ry - (h - n_override)];
        int len = (int)strlen(row);
        uint32_t *px = (uint32_t *)(buf->data + (size_t)y * buf->header.stride);
        for (int x = 0; x < w * DOT; x++) {
            int rx = x / DOT;
            px[x] = palette(rx < len ? row[rx] : '.');
        }
    }
    return buf;
}

/* 当たったときのパフィン：目を X にする */
static lv_draw_buf_t *make_dead_puffin(void)
{
    static char rows[17][19];
    static const char *ptr[18];
    for (int i = 0; i < 17; i++) {
        snprintf(rows[i], sizeof rows[i], "%s", puffin_run_a[i]);
        char *e = strchr(rows[i], 'e');
        if (e)
            *e = 'X';
        ptr[i] = rows[i];
    }
    ptr[17] = NULL;
    return make_sprite(ptr, puffin_feet_jump, 2);
}

/* 玄武岩の柱を並べた岩。cols 本の柱（幅 cw ドット）、高さは heights（ドット）。苔をのせる */
static lv_draw_buf_t *make_rock(int w_px, int h_px, int cols, const int *heights)
{
    int w = w_px / DOT, h = h_px / DOT;
    static char grid[40][40];
    static const char *ptr[41];
    memset(grid, '.', sizeof grid);
    int cw = w / cols;
    for (int c = 0; c < cols; c++) {
        int x0 = c * cw, x1 = (c == cols - 1) ? w : x0 + cw;
        int top = h - heights[c];
        for (int y = top; y < h; y++)
            for (int x = x0; x < x1; x++) {
                char ch = 'b';
                if (x == x0 || x == x0 + 1)
                    ch = 'h';                   /* 光の当たる左の面 */
                if (x == x1 - 1)
                    ch = 'b';
                if (y == top)
                    ch = (c % 2 == 0) ? 'm' : 'c';  /* 柱の上：苔か、明るい面 */
                if (y == top + 1 && c % 2 == 0 && (x - x0) % 2 == 0)
                    ch = 'n';
                if ((y - top) % 7 == 6 && x != x0 && x != x1 - 1)
                    ch = 'h';                   /* 柱の節 */
                grid[y][x] = ch;
            }
    }
    for (int y = 0; y < h; y++) {
        grid[y][w] = '\0';
        ptr[y] = grid[y];
    }
    ptr[h] = NULL;
    return make_sprite(ptr, NULL, 0);
}

/* 遠くの雪山（動かさない）。1 ドット = DOT px で、高さは決まった波の和 */
static lv_draw_buf_t *make_mountains(int h_px)
{
    int w = SCREEN_W / DOT, h = h_px / DOT;
    lv_draw_buf_t *buf = lv_draw_buf_create(SCREEN_W, h_px, LV_COLOR_FORMAT_ARGB8888, 0);
    if (!buf) {
        fprintf(stderr, "out of memory for the mountains\n");
        exit(1);
    }
    for (int rx = 0; rx < w; rx++) {
        /* 遠い山と、手前の低い丘（三角の波を重ねて、ドット絵らしい斜面にする） */
        int far = 0, near = 0;
        static const int far_p[] = { 97, 61, 37 }, far_a[] = { 14, 7, 3 };
        for (int i = 0; i < 3; i++) {
            int t = (rx * 2 + i * 31) % (far_p[i] * 2);
            int tri = t < far_p[i] ? t : far_p[i] * 2 - t;
            far += far_a[i] * tri / far_p[i];
        }
        far += 6;
        int t = (rx + 50) % 140;
        near = (t < 70 ? t : 140 - t) / 9 + 2;
        for (int ry = 0; ry < h; ry++) {
            int from_bottom = h - 1 - ry;
            uint32_t c = 0;
            if (from_bottom < near)
                c = 0xFF93A5BC;                 /* 手前の丘（岩より明るく、遠くに見えるように） */
            else if (from_bottom < far)
                c = from_bottom >= far - 3 && far > 17 ? 0xFFF2F6FA : 0xFFAFBFD1;  /* 高いところは雪 */
            for (int dy = 0; dy < DOT; dy++) {
                uint32_t *px = (uint32_t *)(buf->data + (size_t)(ry * DOT + dy) * buf->header.stride);
                for (int dx = 0; dx < DOT; dx++)
                    px[rx * DOT + dx] = c;
            }
        }
    }
    return buf;
}

/* ---- 画面の部品 ---- */

enum { P_RUN_A, P_RUN_B, P_JUMP, P_DUCK_A, P_DUCK_B, P_DEAD, P_FRAMES };

static lv_draw_buf_t *puffin_img[P_FRAMES];
static lv_draw_buf_t *ob_img[OB_KINDS];
static lv_draw_buf_t *gull_img[2];
static lv_draw_buf_t *cloud_img;

static lv_obj_t *puffin;
static lv_obj_t *ob_obj[RUN_MAX_OB];
static const void *ob_src[RUN_MAX_OB];
static lv_obj_t *pebble[PEBBLES];
static float pebble_x[PEBBLES];
static lv_obj_t *cloud[CLOUDS];
static float cloud_x[CLOUDS];
static lv_obj_t *score_label, *title_label, *hint_label;

static runner_t game;
static uint32_t last_tick;
static uint32_t over_at;
static int saved_hiscore;
static char conf_file[700];
static void (*quit_cb)(void);
static const void *puffin_src;

/* ---- 最高点のファイル：best=123 ---- */

static int conf_load(void)
{
    if (!conf_file[0])
        return 0;
    FILE *f = fopen(conf_file, "r");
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

static void set_src(lv_obj_t *img, const void **cur, const void *src)
{
    if (*cur != src) {
        lv_image_set_src(img, src);
        *cur = src;
    }
}

static void draw(void)
{
    /* パフィン */
    const lv_draw_buf_t *p;
    int frame = (int)(game.dist / 75.0f) % 2;
    if (game.phase == RUN_OVER)
        p = puffin_img[P_DEAD];
    else if (runner_in_air(&game))
        p = puffin_img[P_JUMP];
    else if (runner_ducking(&game))
        p = puffin_img[frame ? P_DUCK_B : P_DUCK_A];
    else if (game.phase == RUN_READY)
        p = puffin_img[P_RUN_A];
    else
        p = puffin_img[frame ? P_RUN_B : P_RUN_A];
    set_src(puffin, &puffin_src, p);
    /* 足は地面に 5 px めり込ませる（砂に立っているように） */
    lv_obj_set_pos(puffin, RUN_PUFFIN_X, GROUND_Y + 5 - p->header.h - (int)game.y);

    /* 障害物 */
    for (int i = 0; i < RUN_MAX_OB; i++) {
        const run_ob_t *o = &game.ob[i];
        if (!o->used) {
            lv_obj_set_hidden(ob_obj[i], true);
            continue;
        }
        const lv_draw_buf_t *img = ob_img[o->kind];
        if (o->kind >= OB_GULL_LOW)
            img = gull_img[(int)((o->x + i * 37) / 90.0f) & 1];   /* 羽ばたく */
        set_src(ob_obj[i], &ob_src[i], img);
        int w, h;
        runner_ob_size(o->kind, &w, &h);
        int y = GROUND_Y - h - (int)runner_ob_height(o->kind);
        if (o->kind < OB_GULL_LOW)
            y += 3;                     /* 岩も少し砂に埋める */
        lv_obj_set_pos(ob_obj[i], (int)o->x, y);
        lv_obj_set_hidden(ob_obj[i], false);
    }

    /* 点 */
    char buf[64];
    if (game.hiscore > 0)
        snprintf(buf, sizeof buf, "HI %05d    %05d", game.hiscore, runner_score(&game));
    else
        snprintf(buf, sizeof buf, "%05d", runner_score(&game));
    lv_label_set_text(score_label, buf);

    if (game.phase == RUN_PLAYING) {
        lv_obj_set_hidden(title_label, true);
        lv_obj_set_hidden(hint_label, true);
    } else {
        lv_label_set_text(title_label, game.phase == RUN_READY ? "SKJAR RUN" : "GAME OVER");
        lv_label_set_text(hint_label, game.phase == RUN_READY
                          ? "Space / W: jump      S: duck      Esc: quit\nPress Space to start"
                          : "Space / Enter: run again      Esc: quit");
        lv_obj_set_hidden(title_label, false);
        lv_obj_set_hidden(hint_label, false);
    }
}

/* 景色（雲と砂の粒）を進める。止まっている間も雲はゆっくり流す */
static void move_scenery(float dt, float speed)
{
    for (int i = 0; i < PEBBLES; i++) {
        pebble_x[i] -= speed * dt;
        if (pebble_x[i] < -12)
            pebble_x[i] += SCREEN_W + 24;
        lv_obj_set_x(pebble[i], (int)pebble_x[i]);
    }
    for (int i = 0; i < CLOUDS; i++) {
        cloud_x[i] -= (speed * 0.06f + 12.0f) * dt;
        if (cloud_x[i] < -130)
            cloud_x[i] += SCREEN_W + 260;
        lv_obj_set_x(cloud[i], (int)cloud_x[i]);
    }
}

static void advance(uint32_t dt_ms)
{
    run_phase_t before = game.phase;
    runner_update(&game, dt_ms);
    move_scenery(dt_ms / 1000.0f, game.phase == RUN_PLAYING ? game.speed : 0.0f);
    if (before == RUN_PLAYING && game.phase == RUN_OVER) {
        over_at = lv_tick_get();
        if (game.hiscore > saved_hiscore) {
            saved_hiscore = game.hiscore;
            conf_save(saved_hiscore);
        }
    }
}

/* 当たったあとは、キーがいったん止んでから（RESTART_QUIET_MS 届かない間があってから）押したときだけ
 * やり直す。キーは押したときしか届かず、離したのはわからない。押しっぱなしの繰り返しや連打は間が短いので、
 * 跳ぼうとして押していたキーでは始まらない */
static void start(uint32_t since_prev_key)
{
    if (game.phase == RUN_OVER &&
        (lv_tick_elaps(over_at) < RESTART_MS || since_prev_key < RESTART_QUIET_MS))
        return;
    runner_start(&game);
}

static void on_key(uint32_t key)
{
    /* Space、W、↑、Enter の前の 1 打からの時間（遊んでいる間の跳ぶキーも数える） */
    static uint32_t last_go_key;
    uint32_t since_prev_key = UINT32_MAX;
    if (key == ' ' || key == 'w' || key == 'W' || key == KEYS_UP || key == KEYS_ENTER) {
        since_prev_key = lv_tick_elaps(last_go_key);
        last_go_key = lv_tick_get();
    }
    switch (key) {
    case KEYS_ESC:
        if (quit_cb)
            quit_cb();
        break;
    case ' ':
    case 'w':
    case 'W':
    case KEYS_UP:
        if (game.phase == RUN_PLAYING)
            runner_jump(&game);
        else
            start(since_prev_key);
        break;
    case KEYS_ENTER:
        if (game.phase != RUN_PLAYING)
            start(since_prev_key);
        break;
    case 's':
    case 'S':
    case KEYS_DOWN:
        runner_duck(&game);
        break;
    default:
        break;
    }
}

void run_view_poll(void)
{
    keys_source_poll();
    uint32_t now = lv_tick_get();
    uint32_t dt = now - last_tick;
    last_tick = now;
    advance(dt);
    draw();
}

void run_view_demo(uint32_t ms, bool crash)
{
    runner_start(&game);
    for (uint32_t t = 0; t < ms; t += 16) {
        runner_autopilot(&game);
        advance(16);
    }
    /* crash なら、そのまま何もせずに走らせて、次の障害物に当たったところで止める */
    if (crash)
        for (int i = 0; i < 60000 && game.phase == RUN_PLAYING; i += 16)
            advance(16);
    draw();
}

static void quit_button_cb(lv_event_t *e)
{
    (void)e;
    if (quit_cb)
        quit_cb();
}

void run_view_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void))
{
    quit_cb = quit;
    if (conf_path)
        snprintf(conf_file, sizeof conf_file, "%s", conf_path);
    saved_hiscore = conf_load();
    runner_init(&game, lv_tick_get() * 2654435761u + 12345u, saved_hiscore);

    /* 絵 */
    puffin_img[P_RUN_A] = make_sprite(puffin_run_a, NULL, 0);
    puffin_img[P_RUN_B] = make_sprite(puffin_run_a, puffin_feet_b, 2);
    puffin_img[P_JUMP] = make_sprite(puffin_run_a, puffin_feet_jump, 2);
    puffin_img[P_DUCK_A] = make_sprite(puffin_duck_a, NULL, 0);
    puffin_img[P_DUCK_B] = make_sprite(puffin_duck_a, puffin_duck_feet_b, 2);
    puffin_img[P_DEAD] = make_dead_puffin();
    static const int small_h[] = { 11, 9 }, tall_h[] = { 18, 15 }, wide_h[] = { 8, 10, 7, 9 };
    ob_img[OB_ROCK_SMALL] = make_rock(40, 55, 2, small_h);
    ob_img[OB_ROCK_TALL] = make_rock(50, 90, 2, tall_h);
    ob_img[OB_ROCK_WIDE] = make_rock(100, 50, 4, wide_h);
    gull_img[0] = make_sprite(gull_up, NULL, 0);
    gull_img[1] = make_sprite(gull_down, NULL, 0);
    ob_img[OB_GULL_LOW] = ob_img[OB_GULL_MID] = ob_img[OB_GULL_HIGH] = gull_img[0];
    cloud_img = make_sprite(cloud_rows, NULL, 0);

    /* 空 */
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x86BCE4), 0);
    lv_obj_set_style_bg_grad_color(screen, lv_color_hex(0xDDEDF5), 0);
    lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(screen, false);

    for (int i = 0; i < CLOUDS; i++) {
        cloud[i] = lv_image_create(screen);
        lv_image_set_src(cloud[i], cloud_img);
        cloud_x[i] = 150.0f + i * 520.0f + (i % 2) * 90.0f;
        lv_obj_set_pos(cloud[i], (int)cloud_x[i], 40 + (i * 53) % 110);
    }

    /* 雪山（地面の上に置く） */
    lv_obj_t *mountains = lv_image_create(screen);
    lv_image_set_src(mountains, make_mountains(150));
    lv_obj_set_pos(mountains, 0, GROUND_Y - 150);

    /* 黒い砂浜 */
    lv_obj_t *ground = lv_obj_create(screen);
    lv_obj_remove_style_all(ground);
    lv_obj_set_size(ground, SCREEN_W, SCREEN_H - GROUND_Y);
    lv_obj_set_pos(ground, 0, GROUND_Y);
    lv_obj_set_style_bg_color(ground, lv_color_hex(0x24262C), 0);
    lv_obj_set_style_bg_opa(ground, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(ground, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(ground, DOT, 0);
    lv_obj_set_style_border_color(ground, lv_color_hex(0x40444E), 0);

    srand(20261206u);
    for (int i = 0; i < PEBBLES; i++) {
        pebble[i] = lv_obj_create(screen);
        lv_obj_remove_style_all(pebble[i]);
        lv_obj_set_size(pebble[i], DOT * (1 + rand() % 2), DOT);
        lv_obj_set_style_bg_color(pebble[i], lv_color_hex(rand() % 3 ? 0x4A4E58 : 0x6A6E78), 0);
        lv_obj_set_style_bg_opa(pebble[i], LV_OPA_COVER, 0);
        pebble_x[i] = (float)(rand() % SCREEN_W);
        lv_obj_set_pos(pebble[i], (int)pebble_x[i], GROUND_Y + 12 + DOT * (rand() % 13));
    }

    for (int i = 0; i < RUN_MAX_OB; i++) {
        ob_obj[i] = lv_image_create(screen);
        lv_obj_set_hidden(ob_obj[i], true);
    }
    puffin = lv_image_create(screen);

    score_label = lv_label_create(screen);
    lv_obj_set_style_text_font(score_label, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(score_label, lv_color_hex(0x2B3440), 0);
    lv_obj_align(score_label, LV_ALIGN_TOP_RIGHT, -40, 24);

    title_label = lv_label_create(screen);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_40, 0);
    lv_obj_set_style_text_color(title_label, lv_color_hex(0x1B1D24), 0);
    lv_obj_align(title_label, LV_ALIGN_CENTER, 0, -110);

    /* 終わるボタン（左上。点は右上）。物理キーの Esc を知らなくても、タッチで終われるように */
    lv_obj_t *quit_btn = lv_button_create(screen);
    lv_obj_set_size(quit_btn, 60, 60);
    lv_obj_align(quit_btn, LV_ALIGN_TOP_LEFT, 10, 10);
    lv_obj_set_style_radius(quit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(quit_btn, lv_color_hex(0x1B1D24), 0);
    lv_obj_set_style_bg_opa(quit_btn, LV_OPA_50, 0);
    lv_obj_set_style_shadow_width(quit_btn, 0, 0);
    lv_obj_add_event_cb(quit_btn, quit_button_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *quit_x = lv_label_create(quit_btn);
    lv_obj_set_style_text_font(quit_x, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(quit_x, lv_color_white(), 0);
    lv_label_set_text(quit_x, LV_SYMBOL_CLOSE);
    lv_obj_center(quit_x);

    hint_label = lv_label_create(screen);
    lv_obj_set_style_text_color(hint_label, lv_color_hex(0x2B3440), 0);
    lv_obj_set_style_text_align(hint_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(hint_label, LV_ALIGN_CENTER, 0, -45);

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_set_extended(true);
    keys_source_enable(true);
    last_tick = lv_tick_get();
    draw();
}

/* ---- 紹介の動画用（--record）：キーを押したことにする・時間を進める ---- */

void run_view_press(uint32_t key)
{
    on_key(key);
}

void run_view_step(uint32_t dt_ms)
{
    advance(dt_ms);
    draw();
}

const runner_t *run_view_game(void)
{
    return &game;
}
