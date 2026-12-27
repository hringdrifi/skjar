/*
 * skjar-rogue の画面。1920 × 480 の横長：左 400 px に状態と持ち物、右に地図（上の 32 px は伝言の 2 行）。
 *
 * 地図は 1 マス = 32 px（16 × 16 ドットのドット絵を 2 倍）。主人公のまわり 47 × 14 マスを見せ、歩くと
 * カメラがなめらかについていく。描き方（CM0 はソフトウェアで描くので、全部自分のメモリに描いて、
 * LVGL には画像として渡す）：
 *   1. 明かり：主人公の松明（ちらつく）、明るい部屋の火鉢、溶岩、光る魔物、石。それぞれ壁でさえぎられる
 *      （game_fov）。マスごとの色つきの明るさを、マスの角で平均し、ドットごとに補間してなめらかにする。
 *   2. 見えているマスはその明かりで照らし、炎・溶岩・光る目はそのままの色で光らせる。前に見たマスは、
 *      色を抜いた暗い青で覚えている。見たことのないマスは黒。
 *   3. 魔物と主人公は 1 マス動くのを 110 ms で補間し、攻めると相手のほうへ踏み込む。当たると白く光り、
 *      主人公が傷を負うと画面が揺れる。火花、血しぶき、火の粉、数字が飛ぶ。
 * 地図は 40 ms ごと（25 コマ / 秒）に描き直す。左の状態は、ターンが進んだときだけ描き直す。
 *
 * キー：h j k l y u b n（↑ ↓ ← →、数字のキーでも）で歩く、Shift で走る、. か 5 で休む、s で探す、
 *       > < か Enter で階段、q 飲む、r 読む、e 食べる、w 持つ・着る、d 置く、m で音を消す・出す、
 *       ? でキーの一覧、Esc で終わる。
 */
#include "rogue_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "keys_source.h"
#include "sound.h"
#include "sprites.h"

#define SCREEN_H    480
#define SIDE_W      400
#define MAPIMG_W    1520
#define TILE        32
#define DOTPX       2
#define MSG_H       32
#define VIEW_X0     8
#define VIEW_Y0     MSG_H
#define VIEW_W      (47 * TILE)
#define VIEW_H      (14 * TILE)
#define WORLD_W     (MAP_W * TILE)
#define WORLD_H     (MAP_H * TILE)
#define FRAME_MS    40
#define MOVE_MS     110
#define LUNGE_MS    160
#define FADE_MS     450
#define MAX_PART    420
#define MAX_FLOAT   16

#define ACCENT      0xF2B43A    /* 琥珀：題と、選ぶときの問いだけ */

typedef enum { VM_NORMAL, VM_PICK, VM_QUIT, VM_HELP } view_mode_t;

typedef struct {
    int id;
    float x, y;             /* 描く場所（世界の px） */
    float fx, fy, tx, ty;   /* 補間の始めと終わり */
    uint32_t t0;
    uint32_t flash_until, flash_rgb;
    float lx, ly;           /* 踏み込む向き */
    uint32_t lunge_t0;
} actor_t;

typedef struct {
    float x, y, vx, vy, g, life, max;
    uint32_t rgb;
    uint8_t size;
    bool glow;
} particle_t;

typedef struct {
    float x, y, life, max;
    uint32_t rgb;
    char txt[16];
} floater_t;

static game_t G;
static lv_draw_buf_t *side_buf, *map_buf;
static lv_obj_t *side_img, *map_img;
static void (*quit_cb)(void);
static char conf_file[700];
static int best_score;
static bool sound_on = true;
static uint32_t now_ms, last_frame;
static bool side_dirty = true;
static view_mode_t mode;
static char pick_action;
static char notice[MSG_LEN];
static uint32_t end_at;
static game_phase_t shown_phase;
static uint32_t fx_rng = 0x1234567u;

static int lr[MAP_H][MAP_W], lg[MAP_H][MAP_W], lb[MAP_H][MAP_W], lm[MAP_H][MAP_W];
static int cr[MAP_H + 1][MAP_W + 1], cg[MAP_H + 1][MAP_W + 1], cb[MAP_H + 1][MAP_W + 1], cm[MAP_H + 1][MAP_W + 1];

static actor_t act[MAX_MON], pact;
static particle_t part[MAX_PART];
static int part_n;
static floater_t flo[MAX_FLOAT];
static float camx, camy;
static bool cam_snap = true;
static uint32_t shake_until;
static float shake_amp;
static uint32_t fade_t0;
static float fade = 1.0f;
static int shake_dx, shake_dy;

/* ---- 小さな道具 ---- */

static float frand(void)
{
    fx_rng = fx_rng * 1664525u + 1013904223u;
    return (float)(fx_rng >> 8) / 16777216.0f;
}

static float frange(float a, float b)
{
    return a + (b - a) * frand();
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline uint32_t *row_of(lv_draw_buf_t *b, int y)
{
    return (uint32_t *)(b->data + (size_t)y * b->header.stride);
}

static void fill_rect(lv_draw_buf_t *b, int x, int y, int w, int h, uint32_t rgb)
{
    int x0 = clampi(x, 0, (int)b->header.w), x1 = clampi(x + w, 0, (int)b->header.w);
    int y0 = clampi(y, 0, (int)b->header.h), y1 = clampi(y + h, 0, (int)b->header.h);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *p = row_of(b, yy);
        for (int xx = x0; xx < x1; xx++)
            p[xx] = 0xFF000000u | rgb;
    }
}

static void darken_rect(lv_draw_buf_t *b, int x, int y, int w, int h, int num, int den)
{
    int x0 = clampi(x, 0, (int)b->header.w), x1 = clampi(x + w, 0, (int)b->header.w);
    int y0 = clampi(y, 0, (int)b->header.h), y1 = clampi(y + h, 0, (int)b->header.h);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *p = row_of(b, yy);
        for (int xx = x0; xx < x1; xx++) {
            uint32_t c = p[xx];
            int r = (int)((c >> 16) & 255) * num / den, g = (int)((c >> 8) & 255) * num / den, bl = (int)(c & 255) * num / den;
            p[xx] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
        }
    }
}

static uint32_t scale_rgb(uint32_t rgb, float k)
{
    int r = (int)(((rgb >> 16) & 255) * k), g = (int)(((rgb >> 8) & 255) * k), b = (int)((rgb & 255) * k);
    return ((uint32_t)clampi(r, 0, 255) << 16) | ((uint32_t)clampi(g, 0, 255) << 8) | (uint32_t)clampi(b, 0, 255);
}

/* ---- 字（unscii_8 を 8 × 8 の表にして、拡大して描く） ---- */

#define FONT_ROWS 10
static uint8_t font8[96][FONT_ROWS];

/* 字の上の端をそろえる：全部の字の、いちばん上のドットが 0 行目になるようにずらす（下にはみ出す字の、
 * 下がりの部分も入るように 10 行とっておく） */
static void font_init(void)
{
    const lv_font_t *f = &lv_font_unscii_8;
    static int top_of[96];
    static const uint8_t *bits_of[96];
    static lv_font_glyph_dsc_t dsc_of[96];
    int min_top = 99;
    for (int c = 32; c < 127; c++) {
        lv_font_glyph_dsc_t g;
        memset(&g, 0, sizeof g);
        if (!lv_font_get_glyph_dsc(f, &g, (uint32_t)c, 0) || g.box_w == 0 || g.box_h == 0)
            continue;
        g.req_raw_bitmap = 1;
        const uint8_t *bits = f->get_glyph_bitmap(&g, NULL);
        if (!bits)
            continue;
        dsc_of[c - 32] = g;
        bits_of[c - 32] = bits;
        top_of[c - 32] = f->line_height - f->base_line - g.box_h - g.ofs_y;
        if (top_of[c - 32] < min_top)
            min_top = top_of[c - 32];
    }
    for (int c = 0; c < 96; c++) {
        const lv_font_glyph_dsc_t *g = &dsc_of[c];
        if (!bits_of[c])
            continue;
        for (int y = 0; y < g->box_h; y++)
            for (int x = 0; x < g->box_w; x++) {
                uint32_t bit = (uint32_t)(y * g->box_w + x);
                if ((bits_of[c][bit >> 3] >> (7 - (bit & 7))) & 1) {
                    int ry = top_of[c] - min_top + y, rx = g->ofs_x + x;
                    if (ry >= 0 && ry < FONT_ROWS && rx >= 0 && rx < 8)
                        font8[c][ry] |= (uint8_t)(0x80 >> rx);
                }
            }
    }
}

/* sx2：横の倍率の 2 倍（3 なら 1.5 倍）、sy：縦の倍率。描いた幅を返す */
static int draw_text(lv_draw_buf_t *b, int x, int y, const char *s, uint32_t rgb, int sx2, int sy)
{
    int cw = 8 * sx2 / 2, x0 = x;
    int bw = (int)b->header.w, bh = (int)b->header.h;
    for (; *s; s++, x += cw) {
        int c = (unsigned char)*s;
        if (c < 32 || c > 126)
            continue;
        const uint8_t *gl = font8[c - 32];
        for (int ry = 0; ry < FONT_ROWS; ry++) {
            if (!gl[ry])
                continue;
            for (int oy = 0; oy < sy; oy++) {
                int py = y + ry * sy + oy;
                if (py < 0 || py >= bh)
                    continue;
                uint32_t *p = row_of(b, py);
                for (int ox = 0; ox < cw; ox++) {
                    int src = ox * 2 / sx2;
                    int px = x + ox;
                    if (px >= 0 && px < bw && ((gl[ry] << src) & 0x80))
                        p[px] = 0xFF000000u | rgb;
                }
            }
        }
    }
    return x - x0;
}

static int text_w(const char *s, int sx2)
{
    return (int)strlen(s) * (8 * sx2 / 2);
}

/* 影つきの字 */
static void draw_text_sh(lv_draw_buf_t *b, int x, int y, const char *s, uint32_t rgb, int sx2, int sy)
{
    draw_text(b, x + sy / 2 + 1, y + sy / 2 + 1, s, 0x08070A, sx2, sy);
    draw_text(b, x, y, s, rgb, sx2, sy);
}

/* ---- 最高点と、音を出すかどうかのファイル：best=123、sound=1 ---- */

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
        else if (strncmp(line, "sound=", 6) == 0)
            sound_on = atoi(line + 6) != 0;
    fclose(f);
    return best > 0 && best < 100000000 ? best : 0;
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
    fprintf(f, "best=%d\nsound=%d\n", best_score, sound_on);
    fclose(f);
}

/* ---- 粒と数字 ---- */

static void spawn(float x, float y, float vx, float vy, float g, float life, uint32_t rgb, int size, bool glow)
{
    if (part_n >= MAX_PART)
        return;
    particle_t *p = &part[part_n++];
    p->x = x;
    p->y = y;
    p->vx = vx;
    p->vy = vy;
    p->g = g;
    p->life = p->max = life;
    p->rgb = rgb;
    p->size = (uint8_t)size;
    p->glow = glow;
}

static void burst(float x, float y, int n, uint32_t rgb, float speed, float life, float g, bool glow)
{
    for (int i = 0; i < n; i++) {
        float a = frange(0.0f, 6.2832f), v = frange(speed * 0.3f, speed);
        spawn(x, y, cosf(a) * v, sinf(a) * v - speed * 0.3f, g, frange(life * 0.6f, life), rgb,
              frand() < 0.3f ? 3 : 2, glow);
    }
}

static void floater(float x, float y, uint32_t rgb, const char *txt)
{
    int slot = 0;
    for (int i = 0; i < MAX_FLOAT; i++) {
        if (flo[i].life <= 0) {
            slot = i;
            break;
        }
        if (flo[i].life < flo[slot].life)
            slot = i;
    }
    floater_t *f = &flo[slot];
    f->x = x;
    f->y = y;
    f->life = f->max = 0.9f;
    f->rgb = rgb;
    snprintf(f->txt, sizeof f->txt, "%s", txt);
}

/* ---- 動き ---- */

static void sync_actor(actor_t *a, int id, int x, int y, bool snap)
{
    float tx = (float)(x * TILE), ty = (float)(y * TILE);
    if (a->id != id || snap) {
        a->id = id;
        a->x = a->fx = a->tx = tx;
        a->y = a->fy = a->ty = ty;
        a->t0 = 0;
    } else if (tx != a->tx || ty != a->ty) {
        a->fx = a->x;
        a->fy = a->y;
        a->tx = tx;
        a->ty = ty;
        a->t0 = now_ms;
    }
}

static void sync_actors(bool snap)
{
    for (int i = 0; i < MAX_MON; i++) {
        if (!G.mon[i].used) {
            act[i].id = 0;
            continue;
        }
        sync_actor(&act[i], G.mon[i].id, G.mon[i].x, G.mon[i].y, snap);
    }
    sync_actor(&pact, -1, G.px, G.py, snap);
}

static void update_actor(actor_t *a)
{
    if (!a->t0)
        return;
    float p = (float)(now_ms - a->t0) / MOVE_MS;
    if (p >= 1.0f) {
        a->x = a->tx;
        a->y = a->ty;
        a->t0 = 0;
        return;
    }
    float e = p * (2.0f - p);
    a->x = a->fx + (a->tx - a->fx) * e;
    a->y = a->fy + (a->ty - a->fy) * e;
}

static void lunge(actor_t *a, int dx, int dy)
{
    float len = sqrtf((float)(dx * dx + dy * dy));
    if (len <= 0)
        return;
    a->lx = dx / len;
    a->ly = dy / len;
    a->lunge_t0 = now_ms;
}

static int actor_at(int x, int y)
{
    return game_monster_at(&G, x, y);
}

static uint32_t blood_of(mon_kind_t k)
{
    switch (k) {
    case M_OOZE:   return 0x5ACB7E;
    case M_DRAUGR: return 0xD8CCA8;
    case M_WISP:   return 0xFF9A30;
    case M_WRAITH: return 0xA8DCF0;
    case M_WYRM:   return 0xFF6A1C;
    default:       return 0xB0242A;
    }
}

/* ---- 音 ---- */

/* 魔物の声の高さ（小さいものほど高い） */
static float mon_pitch(int kind)
{
    static const float p[M_KINDS] = { 1.7f, 1.5f, 1.25f, 1.35f, 0.8f, 0.95f, 1.5f, 1.15f, 0.7f, 0.6f };
    return kind >= 0 && kind < M_KINDS ? p[kind] : 1.0f;
}

/* 中身が知らせたことを鳴らす。1 ターンの出来事は一度に届くので、起きた順に少しずつずらす */
static void play_events(void)
{
    int at = 0, foe = 0;        /* foe：魔物の攻撃の始まり（主人公の攻撃のあと） */
    for (int i = 0; i < G.ev_count; i++) {
        const game_event_t *e = &G.ev[i];
        float pan = (float)(e->x - G.px) * 0.3f, foe_pan = (float)(e->from_x - G.px) * 0.3f;
        float vary = frange(0.94f, 1.06f);
        switch (e->type) {
        case EV_HIT:
            snd_play(SND_HIT, vary, pan, 0.8f + 0.03f * (float)clampi(e->value, 0, 12), at);
            foe = 130;
            break;
        case EV_MISS:
            snd_play(SND_SWING, vary, pan, 1.0f, at);
            foe = 130;
            break;
        case EV_KILL:
            snd_play(SND_KILL, mon_pitch(e->kind) * vary, pan, 1.0f, at + 50);
            foe = 200;
            break;
        case EV_HURT:
            snd_play(SND_HURT, vary, foe_pan, 0.75f + 0.04f * (float)clampi(e->value, 0, 10), at + foe);
            foe += 90;
            break;
        case EV_DODGE:
            snd_play(SND_SWING, 1.35f * vary, foe_pan, 0.7f, at + foe);
            foe += 90;
            break;
        case EV_HEAL:
            snd_play(e->kind == 0 ? SND_HEAL : SND_GLOW, 1.0f, 0.0f, 1.0f, at);
            break;
        case EV_PICKUP:
            if (e->kind == IC_STONE)
                snd_play(SND_GLOW, 1.0f, 0.0f, 1.2f, at);
            else
                snd_play(e->kind == IC_GOLD ? SND_GOLD : SND_ITEM, vary, 0.0f, 1.0f, at);
            break;
        case EV_LEVEL_UP:
            snd_play(SND_LEVEL, 1.0f, 0.0f, 1.0f, at + 220);
            break;
        case EV_STAIRS:         /* kind が 1 なら降りる：だんだん低く遠くなる足音 */
            for (int k = 0; k < 5; k++)
                snd_play(SND_STEP, e->kind ? 1.15f - 0.09f * (float)k : 0.8f + 0.09f * (float)k, k % 2 ? 0.25f : -0.25f,
                         2.0f - 0.25f * (float)k, 115 * k);
            break;
        case EV_TELEPORT:
            snd_play(SND_TELEPORT, 1.0f, 0.0f, 1.0f, at);
            break;
        case EV_FOUND:
            snd_play(SND_FOUND, 1.0f, pan, 1.0f, at);
            break;
        case EV_DIE:
            snd_play(SND_DIE, 1.0f, 0.0f, 1.0f, at + foe + 180);
            break;
        case EV_WIN:
            snd_play(SND_WIN, 1.0f, 0.0f, 1.0f, at);
            break;
        case EV_STEAL:
            snd_play(SND_STEAL, vary, pan, 1.0f, at + foe);
            snd_play(SND_GOLD, 0.8f, pan, 0.7f, at + foe + 120);
            foe += 90;
            break;
        case EV_USE:            /* 使う音のあとに、効き目の音 */
            snd_play(e->kind == IC_POTION ? SND_DRINK : e->kind == IC_SCROLL ? SND_READ : e->kind == IC_FOOD ? SND_EAT
                     : SND_EQUIP, e->kind == IC_ARMOR ? 0.75f : 1.0f, 0.0f, 1.0f, 0);
            at = 380;
            break;
        case EV_DROP:
            snd_play(SND_DROP, vary, 0.0f, 1.0f, 0);
            break;
        }
    }
}

/* 歩いた数だけ足音を鳴らす。走ったときは、続けて速く（4 つまで） */
static void play_steps(int steps)
{
    static bool left;
    bool water = G.tile[G.py][G.px] == T_WATER;
    for (int i = 0; i < steps && i < 4; i++) {
        left = !left;
        snd_play(water ? SND_SPLASH : SND_STEP, frange(0.88f, 1.12f), left ? -0.15f : 0.15f, 1.0f, 75 * i);
    }
}

/* 見えている火鉢と溶岩の近さから、まわりの音を決める。深いほど風は弱い */
static void update_ambience(void)
{
    float fire = 0.0f, lava = 0.0f;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            int t = G.tile[y][x];
            if ((t != T_BRAZIER && t != T_LAVA) || !(G.flags[y][x] & CF_VISIBLE))
                continue;
            float d = hypotf((float)(x - G.px), (float)(y - G.py));
            float near = 1.0f / (1.0f + d * d * 0.06f);
            if (t == T_BRAZIER)
                fire = fmaxf(fire, near);
            else
                lava = fmaxf(lava, near);
        }
    snd_ambience(1.0f - 0.05f * (float)G.depth, fire, lava);
}

/* 中身が知らせたことから、粒・数字・揺れを作る */
static void handle_events(void)
{
    char t[16];
    for (int i = 0; i < G.ev_count; i++) {
        const game_event_t *e = &G.ev[i];
        float cx = (float)(e->x * TILE + TILE / 2), cy = (float)(e->y * TILE + TILE / 2);
        switch (e->type) {
        case EV_HIT: {
            int m = actor_at(e->x, e->y);
            if (m >= 0) {
                act[m].flash_until = now_ms + 120;
                act[m].flash_rgb = 0xFFFFFF;
            }
            lunge(&pact, e->x - G.px, e->y - G.py);
            burst(cx, cy, 10, 0xFFE8A0, 170.0f, 0.35f, 420.0f, true);
            snprintf(t, sizeof t, "%d", e->value);
            floater(cx, cy - 10, 0xFFFFFF, t);
            break;
        }
        case EV_MISS:
            lunge(&pact, e->x - G.px, e->y - G.py);
            floater(cx, cy - 10, 0x9A98A4, "miss");
            break;
        case EV_KILL:
            burst(cx, cy, 26, blood_of((mon_kind_t)e->kind), 190.0f, 0.6f, 380.0f, e->kind == M_WISP || e->kind == M_WYRM);
            burst(cx, cy, 8, 0x5A5860, 50.0f, 0.9f, -30.0f, false);
            break;
        case EV_HURT: {
            int m = actor_at(e->from_x, e->from_y);
            if (m >= 0)
                lunge(&act[m], G.px - e->from_x, G.py - e->from_y);
            pact.flash_until = now_ms + 140;
            pact.flash_rgb = 0xFF4A3A;
            shake_until = now_ms + 220;
            shake_amp = 3.0f + (float)(e->value > 8 ? 8 : e->value);
            burst(cx, cy, 8, 0xB0242A, 140.0f, 0.45f, 400.0f, false);
            snprintf(t, sizeof t, "-%d", e->value);
            floater(cx, cy - 10, 0xFF5A48, t);
            break;
        }
        case EV_DODGE: {
            int m = actor_at(e->from_x, e->from_y);
            if (m >= 0)
                lunge(&act[m], G.px - e->from_x, G.py - e->from_y);
            floater(cx, cy - 10, 0x9A98A4, "dodge");
            break;
        }
        case EV_HEAL: {
            static const uint32_t tone[] = { 0x7AE08A, 0xFFA040, 0xFF5A48, 0xD0E0F0 };
            uint32_t rgb = tone[e->kind & 3];
            for (int k = 0; k < 18; k++)
                spawn(cx + frange(-12, 12), cy + frange(-4, 14), frange(-8, 8), frange(-70, -30), -20.0f,
                      frange(0.6f, 1.0f), rgb, 2, true);
            if (e->value > 0) {
                snprintf(t, sizeof t, "+%d", e->value);
                floater(cx, cy - 12, 0x8AF09A, t);
            }
            break;
        }
        case EV_PICKUP:
            if (e->kind == IC_GOLD)
                burst(cx, cy + 4, 10, 0xFFD860, 90.0f, 0.5f, 260.0f, true);
            else
                burst(cx, cy + 4, 6, 0xE8E4D8, 60.0f, 0.4f, 200.0f, true);
            break;
        case EV_LEVEL_UP:
            for (int k = 0; k < 32; k++) {
                float a = (float)k * 6.2832f / 32;
                spawn(cx, cy, cosf(a) * 120.0f, sinf(a) * 120.0f, 0.0f, 0.7f, 0xFFD860, 3, true);
            }
            floater(cx, cy - 22, 0xFFD860, "LEVEL UP");
            break;
        case EV_STAIRS:
        case EV_TELEPORT:
            cam_snap = true;
            fade_t0 = now_ms;
            part_n = 0;
            if (e->type == EV_TELEPORT)
                for (int k = 0; k < 24; k++)
                    spawn(cx + frange(-16, 16), cy + frange(-16, 16), frange(-30, 30), frange(-60, -10), 0.0f,
                          frange(0.4f, 0.9f), 0xB088F0, 2, true);
            break;
        case EV_FOUND:
            burst(cx, cy, 14, 0x8A8680, 80.0f, 0.7f, 200.0f, false);
            break;
        case EV_DIE:
            burst(cx, cy, 40, 0xB0242A, 220.0f, 0.9f, 380.0f, false);
            shake_until = now_ms + 400;
            shake_amp = 10.0f;
            break;
        case EV_WIN:
            for (int k = 0; k < 60; k++)
                spawn(cx, cy, frange(-160, 160), frange(-260, -60), 300.0f, frange(0.8f, 1.6f),
                      k % 2 ? 0xFFD860 : 0xFF8A3A, 3, true);
            break;
        case EV_STEAL:
            for (int k = 0; k < 14; k++)
                spawn(cx + frange(-10, 10), cy + frange(-10, 10), frange(-60, 60), frange(-80, 0), 120.0f,
                      frange(0.5f, 0.9f), 0x262A3A, 3, false);
            snprintf(t, sizeof t, "-%d gold", e->value);
            floater((float)(G.px * TILE + TILE / 2), (float)(G.py * TILE), 0xFFD860, t);
            break;
        case EV_USE:            /* 音だけ */
        case EV_DROP:
            break;
        }
    }
    game_clear_events(&G);
}

/* ---- 明かり ---- */

typedef struct {
    int cx, cy;
    float r2;
    int r, g, b;
} lamp_t;

static void lamp_cb(int x, int y, void *user)
{
    const lamp_t *l = user;
    int dx = x - l->cx, dy = y - l->cy;
    float d2 = (float)(dx * dx + dy * dy);
    if (d2 >= l->r2)
        return;
    float q = 1.0f - d2 / l->r2;
    float f = q * (0.35f + 0.65f * q);
    lr[y][x] += (int)(l->r * f);
    lg[y][x] += (int)(l->g * f);
    lb[y][x] += (int)(l->b * f);
}

static void lamp(int x, int y, float radius, uint32_t rgb, float power)
{
    lamp_t l = { x, y, radius * radius, (int)(((rgb >> 16) & 255) * power), (int)(((rgb >> 8) & 255) * power),
                 (int)((rgb & 255) * power) };
    game_fov(&G, x, y, (int)ceilf(radius), lamp_cb, &l);
}

static void compute_light(float t)
{
    memset(lr, 0, sizeof lr);
    memset(lg, 0, sizeof lg);
    memset(lb, 0, sizeof lb);
    int tx0 = (int)camx / TILE - 10, tx1 = ((int)camx + VIEW_W) / TILE + 10;
    int ty0 = (int)camy / TILE - 10, ty1 = ((int)camy + VIEW_H) / TILE + 10;

    /* 主人公の松明：ゆらぐ */
    float flick = 1.0f + 0.07f * sinf(t * 11.0f) + 0.05f * sinf(t * 23.7f + 1.3f) + 0.03f * sinf(t * 47.0f);
    lamp(G.px, G.py, (TORCH_RADIUS + 0.5f) * (0.97f + 0.03f * flick), 0xFFBE78, 1.15f * flick);
    if (G.has_stone)
        lamp(G.px, G.py, 3.5f, 0xFF5A30, 0.5f + 0.15f * sinf(t * 3.0f));

    for (int y = ty0 < 0 ? 0 : ty0; y < MAP_H && y <= ty1; y++)
        for (int x = tx0 < 0 ? 0 : tx0; x < MAP_W && x <= tx1; x++) {
            int tl = G.tile[y][x];
            if (tl == T_BRAZIER) {
                float ph = (float)((x * 7 + y * 13) % 17);
                float fl = 1.0f + 0.08f * sinf(t * 9.0f + ph) + 0.05f * sinf(t * 21.0f + ph * 2.0f);
                lamp(x, y, BRAZIER_RADIUS + 0.5f, 0xFF9A50, 1.0f * fl);
            } else if (tl == T_LAVA) {
                lamp(x, y, 2.6f, 0xFF5A1E, 0.55f + 0.1f * sinf(t * 2.0f + (float)(x + y)));
            }
        }
    for (int i = 0; i < MAX_MON; i++) {
        const monster_t *m = &G.mon[i];
        if (!m->used || !(game_mon_info(m->kind)->flags & MF_GLOW))
            continue;
        uint32_t rgb = m->kind == M_WRAITH ? 0x7AC8FF : m->kind == M_WISP ? 0xFF9A40 : 0xFF6A2A;
        lamp(m->x, m->y, 3.5f, rgb, 0.9f + 0.1f * sinf(t * 8.0f + (float)i));
    }
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++)
        if (G.fitem[i].used && G.fitem[i].it.cls == IC_STONE)
            lamp(G.fitem[i].x, G.fitem[i].y, 3.5f, 0xFF6A3A, 0.8f + 0.2f * sinf(t * 3.0f));

    int f = (int)(fade * 256);
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            uint8_t fl = G.flags[y][x];
            if (fl & CF_VISIBLE) {
                lr[y][x] = (clampi(lr[y][x] + 16, 0, 440) * f) >> 8;
                lg[y][x] = (clampi(lg[y][x] + 16, 0, 440) * f) >> 8;
                lb[y][x] = (clampi(lb[y][x] + 22, 0, 440) * f) >> 8;
                lm[y][x] = 0;
            } else {
                lr[y][x] = lg[y][x] = lb[y][x] = 0;
                lm[y][x] = (fl & CF_SEEN) ? f : 0;
            }
        }
    /* マスの角：まわりの 4 マスの平均（地図の外は 0） */
    for (int y = 0; y <= MAP_H; y++)
        for (int x = 0; x <= MAP_W; x++) {
            int r = 0, g = 0, b = 0, m = 0;
            for (int dy = -1; dy <= 0; dy++)
                for (int dx = -1; dx <= 0; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if (xx < 0 || yy < 0 || xx >= MAP_W || yy >= MAP_H)
                        continue;
                    r += lr[yy][xx];
                    g += lg[yy][xx];
                    b += lb[yy][xx];
                    m += lm[yy][xx];
                }
            cr[y][x] = r >> 2;
            cg[y][x] = g >> 2;
            cb[y][x] = b >> 2;
            cm[y][x] = m >> 2;
        }
}

/* ---- 地図を描く ---- */

#define MEM_R 50
#define MEM_G 58
#define MEM_B 92

/* sprite を画面の (sx, sy) に、マス (tx, ty) の明かりで描く。vis：見えているマス（光るドットを光らせる）。
 * flash：0 でなければ、その色の影絵にする */
static void draw_sprite(const sprite_t *s, int sx, int sy, int tx, int ty, bool vis, uint32_t flash)
{
    tx = clampi(tx, 0, MAP_W - 1);
    ty = clampi(ty, 0, MAP_H - 1);
    const int c00[4] = { cr[ty][tx], cg[ty][tx], cb[ty][tx], cm[ty][tx] };
    const int c10[4] = { cr[ty][tx + 1], cg[ty][tx + 1], cb[ty][tx + 1], cm[ty][tx + 1] };
    const int c01[4] = { cr[ty + 1][tx], cg[ty + 1][tx], cb[ty + 1][tx], cm[ty + 1][tx] };
    const int c11[4] = { cr[ty + 1][tx + 1], cg[ty + 1][tx + 1], cb[ty + 1][tx + 1], cm[ty + 1][tx + 1] };
    const int vx0 = VIEW_X0, vx1 = VIEW_X0 + VIEW_W, vy0 = VIEW_Y0, vy1 = VIEW_Y0 + VIEW_H;
    if (sx >= vx1 || sy >= vy1 || sx + SPR * DOTPX <= vx0 || sy + SPR * DOTPX <= vy0)
        return;

    for (int j = 0; j < SPR; j++) {
        int py = sy + j * DOTPX;
        if (py + DOTPX <= vy0 || py >= vy1)
            continue;
        int wj = 2 * j + 1;
        int left[4], right[4];
        for (int k = 0; k < 4; k++) {
            left[k] = (c00[k] * (32 - wj) + c01[k] * wj) >> 5;
            right[k] = (c10[k] * (32 - wj) + c11[k] * wj) >> 5;
        }
        uint32_t *rows[DOTPX];
        for (int r = 0; r < DOTPX; r++)
            rows[r] = (py + r >= vy0 && py + r < vy1) ? row_of(map_buf, py + r) : NULL;
        const uint32_t *src = &s->px[j * SPR];
        for (int i = 0; i < SPR; i++) {
            uint32_t p = src[i];
            uint32_t a = p >> 24;
            if (!a)
                continue;
            int px = sx + i * DOTPX;
            if (px + DOTPX <= vx0 || px >= vx1)
                continue;
            uint32_t out;
            if (flash) {
                out = flash;
            } else if (a == SPR_GLOW && vis) {
                out = scale_rgb(p & 0xFFFFFF, fade);
            } else {
                int wi = 2 * i + 1;
                int Lr = (left[0] * (32 - wi) + right[0] * wi) >> 5;
                int Lg = (left[1] * (32 - wi) + right[1] * wi) >> 5;
                int Lb = (left[2] * (32 - wi) + right[2] * wi) >> 5;
                int Lm = (left[3] * (32 - wi) + right[3] * wi) >> 5;
                int r = (int)((p >> 16) & 255), g = (int)((p >> 8) & 255), b = (int)(p & 255);
                int lum = (r * 77 + g * 150 + b * 29) >> 8;
                int orr = ((r * Lr) >> 8) + ((lum * Lm * MEM_R) >> 16);
                int og = ((g * Lg) >> 8) + ((lum * Lm * MEM_G) >> 16);
                int ob = ((b * Lb) >> 8) + ((lum * Lm * MEM_B) >> 16);
                out = ((uint32_t)(orr > 255 ? 255 : orr) << 16) | ((uint32_t)(og > 255 ? 255 : og) << 8)
                    | (uint32_t)(ob > 255 ? 255 : ob);
            }
            out |= 0xFF000000u;
            for (int r = 0; r < DOTPX; r++) {
                if (!rows[r])
                    continue;
                for (int c = 0; c < DOTPX; c++) {
                    int xx = px + c;
                    if (xx >= vx0 && xx < vx1)
                        rows[r][xx] = out;
                }
            }
        }
    }
}

static bool wallish(int x, int y)
{
    if (x < 0 || y < 0 || x >= MAP_W || y >= MAP_H)
        return true;
    int t = G.tile[y][x];
    return t == T_WALL || t == T_SECRET || t == T_ROCK;
}

static const sprite_t *tile_sprite(int x, int y, uint32_t anim)
{
    uint32_t h = (uint32_t)(x * 73856093) ^ (uint32_t)(y * 19349663);
    switch (G.tile[y][x]) {
    case T_WALL:
    case T_SECRET:
        /* 下が開けていれば、手前を向いた柱の面を見せる */
        if (!wallish(x, y + 1))
            return spr_tile(TS_WALL_FRONT + (int)(h % 4));
        return spr_tile(TS_WALL_TOP + (int)(h % 2));
    case T_CORRIDOR: return spr_tile(TS_CORRIDOR + (int)(h % 2));
    case T_DOOR:     return spr_tile(TS_DOOR);
    case T_DOWN:     return spr_tile(TS_DOWN);
    case T_UP:       return spr_tile(TS_UP);
    case T_WATER:    return spr_tile(TS_WATER + (int)((anim / 260 + h % 4) % 4));
    case T_LAVA:     return spr_tile(TS_LAVA + (int)((anim / 200 + h % 4) % 4));
    default:         return spr_tile(TS_FLOOR + (int)(h % 11 == 0 ? 3 : h % 3));
    }
}

static void draw_particles(int ox, int oy)
{
    const int vx0 = VIEW_X0, vx1 = VIEW_X0 + VIEW_W, vy0 = VIEW_Y0, vy1 = VIEW_Y0 + VIEW_H;
    for (int i = 0; i < part_n; i++) {
        const particle_t *p = &part[i];
        float a = p->life / p->max;
        int x = (int)p->x + ox, y = (int)p->y + oy;
        int sz = p->size;
        int r0 = (int)((p->rgb >> 16) & 255), g0 = (int)((p->rgb >> 8) & 255), b0 = (int)(p->rgb & 255);
        int ai = (int)(a * 256);
        for (int yy = y; yy < y + sz; yy++) {
            if (yy < vy0 || yy >= vy1)
                continue;
            uint32_t *row = row_of(map_buf, yy);
            for (int xx = x; xx < x + sz; xx++) {
                if (xx < vx0 || xx >= vx1)
                    continue;
                uint32_t c = row[xx];
                int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
                if (p->glow) {
                    r += (r0 * ai) >> 8;
                    g += (g0 * ai) >> 8;
                    b += (b0 * ai) >> 8;
                } else {
                    r += ((r0 - r) * ai) >> 8;
                    g += ((g0 - g) * ai) >> 8;
                    b += ((b0 - b) * ai) >> 8;
                }
                row[xx] = 0xFF000000u | ((uint32_t)clampi(r, 0, 255) << 16) | ((uint32_t)clampi(g, 0, 255) << 8)
                        | (uint32_t)clampi(b, 0, 255);
            }
        }
    }
}

static void draw_message_bar(void)
{
    fill_rect(map_buf, 0, 0, MAPIMG_W, MSG_H, 0x0E0D12);
    draw_text(map_buf, 10, 0, G.msg[1], 0x6E6A78, 3, 2);
    if (mode == VM_PICK || mode == VM_QUIT || notice[0]) {
        char buf[MSG_LEN];
        if (mode == VM_QUIT)
            snprintf(buf, sizeof buf, "Really quit?  The game will not be saved.  (y / n)");
        else if (mode == VM_PICK) {
            const char *what = pick_action == 'q' ? "Quaff which potion" : pick_action == 'r' ? "Read which scroll"
                             : pick_action == 'e' ? "Eat what" : pick_action == 'w' ? "Wield or wear what"
                             : "Drop what";
            snprintf(buf, sizeof buf, "%s?  [a-%c, Esc to cancel]", what, 'a' + (G.inv_count ? G.inv_count - 1 : 0));
        } else
            snprintf(buf, sizeof buf, "%s", notice);
        draw_text(map_buf, 10, 16, buf, ACCENT, 3, 2);
    } else {
        bool fresh = G.msg_turn[0] >= G.turn - 1;
        draw_text(map_buf, 10, 16, G.msg[0], fresh ? 0xECE8DE : 0xA8A4B0, 3, 2);
    }
}

static void draw_panel(int w, int h, const char *const *lines, int n, const uint32_t *colors)
{
    int x = VIEW_X0 + (VIEW_W - w) / 2, y = VIEW_Y0 + (VIEW_H - h) / 2;
    darken_rect(map_buf, x, y, w, h, 1, 4);
    fill_rect(map_buf, x, y, w, 2, 0x4A4654);
    fill_rect(map_buf, x, y + h - 2, w, 2, 0x4A4654);
    int ty = y + 24;
    for (int i = 0; i < n; i++) {
        draw_text(map_buf, x + 32, ty, lines[i], colors ? colors[i] : 0xD8D4CA, 3, 2);
        ty += 26;
    }
}

static void draw_help(void)
{
    static const char *const lines[] = {
        "Move        h j k l  y u b n   (arrows and number keys too)",
        "Run         Shift + direction",
        "Rest        .  or  5            Search for hidden doors   s",
        "Stairs      >  <  or Enter",
        "Quaff q   Read r   Eat e   Wield / wear w   Drop d",
        "Sound       m  (on / off)       Quit                      Esc",
        "",
        "Find the Ember Stone on depth 10 and climb back out.",
        "Potions and scrolls are unknown until you try them.",
        "Press any key to close.",
    };
    static const uint32_t col[] = { 0xD8D4CA, 0xD8D4CA, 0xD8D4CA, 0xD8D4CA, 0xD8D4CA, 0xD8D4CA, 0, 0xECE8DE, 0xA8A4B0,
                                    0x7A7684 };
    draw_panel(900, 310, lines, 10, col);
}

static void draw_end(void)
{
    darken_rect(map_buf, VIEW_X0, VIEW_Y0, VIEW_W, VIEW_H, 2, 5);
    bool won = G.phase == G_WON;
    const char *title = won ? "THE STONE IS YOURS" : "YOU DIED";
    int tw = text_w(title, 10);
    int cx = VIEW_X0 + VIEW_W / 2;
    draw_text_sh(map_buf, cx - tw / 2, VIEW_Y0 + 90, title, won ? 0xFFD060 : 0xE0443A, 10, 5);
    char line[120];
    if (won)
        snprintf(line, sizeof line, "You climbed out of the caves with the Ember Stone.");
    else
        snprintf(line, sizeof line, "%c%s.", G.death_cause[0] ? G.death_cause[0] - 32 : ' ',
                 G.death_cause[0] ? G.death_cause + 1 : "");
    draw_text_sh(map_buf, cx - text_w(line, 4) / 2, VIEW_Y0 + 180, line, 0xECE8DE, 4, 3);
    snprintf(line, sizeof line, "Score %d     Best %d     Deepest %d     Level %d", game_score(&G), best_score,
             G.max_depth, G.level);
    draw_text_sh(map_buf, cx - text_w(line, 3) / 2, VIEW_Y0 + 240, line, 0xC8C4BA, 3, 2);
    const char *hint = "Enter: play again      Esc: quit";
    draw_text_sh(map_buf, cx - text_w(hint, 3) / 2, VIEW_Y0 + 300, hint, 0x8A8694, 3, 2);
}

static void render_map(void)
{
    fill_rect(map_buf, 0, MSG_H, MAPIMG_W, SCREEN_H - MSG_H, 0x000000);
    int cx = (int)camx - shake_dx, cy = (int)camy - shake_dy;
    int ox = VIEW_X0 - cx, oy = VIEW_Y0 - cy;
    int tx0 = cx / TILE, ty0 = cy / TILE;
    int tx1 = (cx + VIEW_W) / TILE, ty1 = (cy + VIEW_H) / TILE;
    float t = (float)now_ms / 1000.0f;

    for (int y = ty0 < 0 ? 0 : ty0; y <= ty1 && y < MAP_H; y++)
        for (int x = tx0 < 0 ? 0 : tx0; x <= tx1 && x < MAP_W; x++) {
            uint8_t fl = G.flags[y][x];
            if (!(fl & CF_SEEN) || G.tile[y][x] == T_ROCK)
                continue;
            bool vis = (fl & CF_VISIBLE) != 0;
            int sx = ox + x * TILE, sy = oy + y * TILE;
            if (G.tile[y][x] == T_BRAZIER) {
                draw_sprite(spr_tile(TS_FLOOR), sx, sy, x, y, vis, 0);
                int frame = (int)((now_ms / 140 + (uint32_t)(x * 5 + y * 3)) % 2);
                draw_sprite(spr_brazier(frame), sx, sy, x, y, vis, 0);
            } else {
                draw_sprite(tile_sprite(x, y, now_ms), sx, sy, x, y, vis, 0);
            }
        }

    /* 品物（見たことのあるマスのもの） */
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++) {
        const floor_item_t *f = &G.fitem[i];
        if (!f->used || !(G.flags[f->y][f->x] & CF_SEEN))
            continue;
        bool vis = (G.flags[f->y][f->x] & CF_VISIBLE) != 0;
        int bob = f->it.cls == IC_STONE ? (int)(sinf(t * 3.0f) * 3.0f) : 0;
        draw_sprite(spr_item(&G, &f->it), ox + f->x * TILE, oy + f->y * TILE + bob, f->x, f->y, vis, 0);
    }

    /* 魔物 */
    for (int i = 0; i < MAX_MON; i++) {
        const monster_t *m = &G.mon[i];
        if (!m->used)
            continue;
        bool vis = (G.flags[m->y][m->x] & CF_VISIBLE) != 0;
        if (!vis && G.seeing <= 0)
            continue;
        actor_t *a = &act[i];
        float lx = 0, ly = 0;
        if (a->lunge_t0 && now_ms - a->lunge_t0 < LUNGE_MS) {
            float k = sinf(3.14159f * (float)(now_ms - a->lunge_t0) / LUNGE_MS) * 8.0f;
            lx = a->lx * k;
            ly = a->ly * k;
        }
        float bob = 0;
        if (m->awake) {
            bob = (m->kind == M_BAT || m->kind == M_RAVEN || m->kind == M_WISP || m->kind == M_WRAITH)
                ? sinf(t * 9.0f + (float)a->id) * 3.0f : sinf(t * 4.0f + (float)a->id) * 1.0f;
        }
        uint32_t flash = (a->flash_until && now_ms < a->flash_until) ? a->flash_rgb : 0;
        if (!vis)
            flash = 0x6A4AA8;   /* 「見通す」薬：壁の向こうの影絵 */
        int sx = ox + (int)(a->x + lx), sy = oy + (int)(a->y + ly + bob);
        draw_sprite(spr_monster(m->kind), sx, sy, m->x, m->y, vis, flash);
        if (!m->awake && vis) {
            /* 眠っている：z が上っていく */
            float p = fmodf(t * 0.6f + (float)a->id * 0.37f, 1.0f);
            draw_text(map_buf, sx + 22 + (int)(p * 6), sy - (int)(p * 14), "z", scale_rgb(0xA8B4D0, 1.0f - p), 2, 2);
        }
    }

    /* 主人公 */
    {
        float lx = 0, ly = 0;
        if (pact.lunge_t0 && now_ms - pact.lunge_t0 < LUNGE_MS) {
            float k = sinf(3.14159f * (float)(now_ms - pact.lunge_t0) / LUNGE_MS) * 9.0f;
            lx = pact.lx * k;
            ly = pact.ly * k;
        }
        uint32_t flash = (pact.flash_until && now_ms < pact.flash_until) ? pact.flash_rgb : 0;
        if (G.phase != G_DEAD)
            draw_sprite(spr_player(), ox + (int)(pact.x + lx), oy + (int)(pact.y + ly), G.px, G.py, true, flash);
    }

    draw_particles(ox, oy);

    for (int i = 0; i < MAX_FLOAT; i++) {
        floater_t *f = &flo[i];
        if (f->life <= 0)
            continue;
        float p = 1.0f - f->life / f->max;
        int x = ox + (int)f->x - text_w(f->txt, 4) / 2, y = oy + (int)(f->y - p * 34.0f);
        if (y > VIEW_Y0 && y < VIEW_Y0 + VIEW_H - 24)
            draw_text_sh(map_buf, x, y, f->txt, f->rgb, 4, 2);
    }

    if (G.phase != G_PLAYING && now_ms - end_at > 700)
        draw_end();
    else if (mode == VM_HELP)
        draw_help();

    draw_message_bar();
}

/* ---- 左の状態と持ち物 ---- */

static void bar(int x, int y, int w, int h, int val, int max, uint32_t rgb)
{
    fill_rect(side_buf, x, y, w, h, 0x2A2830);
    int fw = max > 0 ? w * clampi(val, 0, max) / max : 0;
    fill_rect(side_buf, x, y, fw, h, rgb);
    fill_rect(side_buf, x, y, fw, 2, scale_rgb(rgb, 1.3f));
}

static bool pick_matches(const item_t *it)
{
    switch (pick_action) {
    case 'q': return it->cls == IC_POTION;
    case 'r': return it->cls == IC_SCROLL;
    case 'e': return it->cls == IC_FOOD;
    case 'w': return it->cls == IC_WEAPON || it->cls == IC_ARMOR;
    default:  return it->cls != IC_STONE;
    }
}

static void render_side(void)
{
    lv_draw_buf_t *b = side_buf;
    fill_rect(b, 0, 0, SIDE_W, SCREEN_H, 0x16151B);
    fill_rect(b, SIDE_W - 2, 0, 2, SCREEN_H, 0x2A2830);

    draw_text(b, 84, 18, "SKJAR ROGUE", ACCENT, 4, 3);
    draw_text(b, 84, 46, "Lava caves beneath the glacier", 0x6E6A78, 2, 2);

    char line[96];
    const uint32_t ink = 0xD8D4CA, dim = 0x8A8694;
    int y = 86;
    snprintf(line, sizeof line, "Depth %d / %d", G.depth, MAX_DEPTH);
    draw_text(b, 16, y, line, ink, 3, 2);
    snprintf(line, sizeof line, "Turn %d", G.turn);
    draw_text(b, SIDE_W - 16 - text_w(line, 3), y, line, dim, 3, 2);

    y += 28;
    draw_text(b, 16, y, "HP", ink, 3, 2);
    bar(64, y + 2, 200, 12, G.hp, G.max_hp, G.hp * 4 < G.max_hp ? 0xE0443A : 0xB83A30);
    snprintf(line, sizeof line, "%d/%d", G.hp, G.max_hp);
    draw_text(b, SIDE_W - 16 - text_w(line, 3), y, line, ink, 3, 2);

    y += 26;
    snprintf(line, sizeof line, "Str %d/%d", G.str, G.max_str);
    draw_text(b, 16, y, line, G.str < G.max_str ? 0xE07A5A : ink, 3, 2);
    snprintf(line, sizeof line, "Armor %d", game_armor(&G));
    draw_text(b, 160, y, line, ink, 3, 2);
    snprintf(line, sizeof line, "Lv %d", G.level);
    draw_text(b, SIDE_W - 16 - text_w(line, 3), y, line, ink, 3, 2);

    y += 26;
    draw_text(b, 16, y, "XP", ink, 3, 2);
    bar(64, y + 2, 200, 12, G.xp, game_xp_next(&G), 0x8A7A3A);
    snprintf(line, sizeof line, "%d/%d", G.xp, game_xp_next(&G));
    draw_text(b, SIDE_W - 16 - text_w(line, 3), y, line, dim, 3, 2);

    y += 26;
    draw_text(b, 16, y, "Food", ink, 3, 2);
    uint32_t food_rgb = G.food < 100 ? 0xC8402E : G.food < 300 ? 0xC89030 : 0x5A8A44;
    bar(76, y + 2, 188, 12, G.food, 2000, food_rgb);
    const char *hunger = game_hunger(&G);
    draw_text(b, SIDE_W - 16 - text_w(hunger, 3), y, hunger, food_rgb, 3, 2);

    y += 26;
    snprintf(line, sizeof line, "Gold %d", G.gold);
    draw_text(b, 16, y, line, 0xE0C060, 3, 2);
    line[0] = '\0';
    if (G.confused > 0)
        snprintf(line, sizeof line, "Confused");
    if (G.seeing > 0)
        snprintf(line + strlen(line), sizeof line - strlen(line), "%sSeeing", line[0] ? "  " : "");
    draw_text(b, SIDE_W - 16 - text_w(line, 3), y, line, 0xB088F0, 3, 2);

    y += 30;
    fill_rect(b, 16, y, SIDE_W - 32, 2, 0x2A2830);
    y += 8;
    char name[64];
    for (int i = 0; i < INV_MAX; i++, y += 17) {
        if (i >= G.inv_count) {
            if (i == 0)
                draw_text(b, 40, y, "(your pack is empty)", dim, 2, 2);
            continue;
        }
        const item_t *it = &G.inv[i];
        bool lit = mode != VM_PICK || pick_matches(it);
        /* 品物の絵（1 ドット = 1 px） */
        const sprite_t *s = spr_item(&G, it);
        for (int yy = 0; yy < SPR; yy++) {
            uint32_t *row = row_of(b, y + yy);
            for (int xx = 0; xx < SPR; xx++) {
                uint32_t p = s->px[yy * SPR + xx];
                if (p >> 24)
                    row[16 + xx] = 0xFF000000u | (lit ? p : scale_rgb(p, 0.35f));
            }
        }
        game_item_name(&G, it, name, sizeof name);
        const char *tag = i == G.wielded ? "  (in hand)" : i == G.worn ? "  (worn)" : "";
        snprintf(line, sizeof line, "%c) %s%s", 'a' + i, name, tag);
        uint32_t col = !lit ? 0x45434C : it->cls == IC_STONE ? 0xFF8A4A : (tag[0] ? 0xECE8DE : 0xBCB8AE);
        draw_text(b, 40, y, line, col, 2, 2);
    }
    lv_obj_invalidate(side_img);
    side_dirty = false;
}

/* ---- 1 コマ ---- */

static void frame(uint32_t dt_ms)
{
    float dt = dt_ms / 1000.0f;
    if (dt > 0.1f)
        dt = 0.1f;
    float t = (float)now_ms / 1000.0f;

    for (int i = 0; i < MAX_MON; i++)
        if (G.mon[i].used)
            update_actor(&act[i]);
    update_actor(&pact);

    /* カメラ */
    float tx = pact.x + TILE / 2 - VIEW_W / 2.0f, ty = pact.y + TILE / 2 - VIEW_H / 2.0f;
    tx = tx < 0 ? 0 : tx > WORLD_W - VIEW_W ? WORLD_W - VIEW_W : tx;
    ty = ty < 0 ? 0 : ty > WORLD_H - VIEW_H ? WORLD_H - VIEW_H : ty;
    if (cam_snap) {
        camx = tx;
        camy = ty;
        cam_snap = false;
    } else {
        float k = dt * 9.0f > 1.0f ? 1.0f : dt * 9.0f;
        camx += (tx - camx) * k;
        camy += (ty - camy) * k;
    }
    if (now_ms < shake_until) {
        float k = shake_amp * (float)(shake_until - now_ms) / 300.0f;
        shake_dx = (int)frange(-k, k);
        shake_dy = (int)frange(-k, k);
    } else {
        shake_dx = shake_dy = 0;
    }
    fade = fade_t0 && now_ms - fade_t0 < FADE_MS ? (float)(now_ms - fade_t0) / FADE_MS : 1.0f;

    /* 火の粉など：見えているところから湧く */
    int vtx0 = (int)camx / TILE, vtx1 = ((int)camx + VIEW_W) / TILE, vty0 = (int)camy / TILE, vty1 = ((int)camy + VIEW_H) / TILE;
    for (int y = vty0; y <= vty1 && y < MAP_H; y++)
        for (int x = vtx0; x <= vtx1 && x < MAP_W; x++) {
            if (!(G.flags[y][x] & CF_VISIBLE))
                continue;
            float wx = (float)(x * TILE), wy = (float)(y * TILE);
            if (G.tile[y][x] == T_BRAZIER && frand() < dt * 6.0f)
                spawn(wx + 16 + frange(-7, 7), wy + 6, frange(-12, 12), frange(-60, -25), -15.0f, frange(0.8f, 1.6f),
                      frand() < 0.5f ? 0xFF8A2A : 0xFFC860, 2, true);
            else if (G.tile[y][x] == T_LAVA && frand() < dt * 0.7f)
                spawn(wx + frange(4, 28), wy + frange(4, 28), frange(-8, 8), frange(-50, -20), 40.0f, frange(0.3f, 0.6f),
                      0xFFB040, 2, true);
        }
    if (G.phase != G_DEAD && frand() < dt * 4.0f)
        spawn(pact.x + 27 + frange(-2, 2), pact.y + 2, frange(-8, 8), frange(-45, -20), -10.0f, frange(0.5f, 1.0f),
              frand() < 0.5f ? 0xFF8A2A : 0xFFC860, 2, true);
    for (int i = 0; i < MAX_MON; i++) {
        const monster_t *m = &G.mon[i];
        if (m->used && m->kind == M_WISP && (G.flags[m->y][m->x] & CF_VISIBLE) && frand() < dt * 10.0f)
            spawn(act[i].x + 16 + frange(-8, 8), act[i].y + 10, frange(-15, 15), frange(-60, -20), 0.0f,
                  frange(0.3f, 0.6f), 0xFFA040, 2, true);
    }
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++) {
        const floor_item_t *f = &G.fitem[i];
        if (f->used && f->it.cls == IC_STONE && (G.flags[f->y][f->x] & CF_VISIBLE) && frand() < dt * 5.0f)
            spawn((float)(f->x * TILE) + 16 + frange(-8, 8), (float)(f->y * TILE) + 14, frange(-10, 10),
                  frange(-50, -20), 0.0f, frange(0.5f, 1.0f), 0xFF7A4A, 2, true);
    }

    /* 粒を進める */
    int n = 0;
    for (int i = 0; i < part_n; i++) {
        particle_t *p = &part[i];
        p->life -= dt;
        if (p->life <= 0)
            continue;
        p->vy += p->g * dt;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        part[n++] = *p;
    }
    part_n = n;
    for (int i = 0; i < MAX_FLOAT; i++)
        if (flo[i].life > 0)
            flo[i].life -= dt;

    compute_light(t);
    render_map();
    lv_obj_invalidate(map_img);
}

/* ---- キー ---- */

static void new_game(void)
{
    game_new(&G, lv_tick_get() * 2654435761u + 977u);
    mode = VM_NORMAL;
    notice[0] = '\0';
    part_n = 0;
    memset(flo, 0, sizeof flo);
    memset(act, 0, sizeof act);
    memset(&pact, 0, sizeof pact);
    shown_phase = G_PLAYING;
    sync_actors(true);
    cam_snap = true;
    fade_t0 = now_ms ? now_ms : 1;
    side_dirty = true;
    update_ambience();
}

static void after_action(void)
{
    sync_actors(false);
    play_events();
    update_ambience();
    handle_events();
    if (shown_phase == G_PLAYING && G.phase != G_PLAYING) {
        end_at = now_ms;
        int s = game_score(&G);
        if (s > best_score) {
            best_score = s;
            conf_save();
        }
    }
    shown_phase = G.phase;
    side_dirty = true;
}

static bool dir_of(uint32_t key, int *dx, int *dy, bool *run)
{
    *run = false;
    switch (key) {
    case 'H': *run = true; /* fall through */
    case 'h': case '4': case KEYS_LEFT:  *dx = -1; *dy = 0; return true;
    case 'L': *run = true; /* fall through */
    case 'l': case '6': case KEYS_RIGHT: *dx = 1; *dy = 0; return true;
    case 'K': *run = true; /* fall through */
    case 'k': case '8': case KEYS_UP:    *dx = 0; *dy = -1; return true;
    case 'J': *run = true; /* fall through */
    case 'j': case '2': case KEYS_DOWN:  *dx = 0; *dy = 1; return true;
    case 'Y': *run = true; /* fall through */
    case 'y': case '7': *dx = -1; *dy = -1; return true;
    case 'U': *run = true; /* fall through */
    case 'u': case '9': *dx = 1; *dy = -1; return true;
    case 'B': *run = true; /* fall through */
    case 'b': case '1': *dx = -1; *dy = 1; return true;
    case 'N': *run = true; /* fall through */
    case 'n': case '3': *dx = 1; *dy = 1; return true;
    default: return false;
    }
}

static void start_pick(char action)
{
    pick_action = action;
    bool any = false;
    for (int i = 0; i < G.inv_count; i++)
        any |= pick_matches(&G.inv[i]);
    if (!any) {
        const char *what = action == 'q' ? "quaff" : action == 'r' ? "read" : action == 'e' ? "eat"
                         : action == 'w' ? "wield or wear" : "drop";
        snprintf(notice, sizeof notice, "You have nothing to %s.", what);
        return;
    }
    mode = VM_PICK;
}

static void on_key(uint32_t key)
{
    if (G.phase != G_PLAYING) {
        if (key == KEYS_ESC) {
            if (quit_cb)
                quit_cb();
        } else if ((key == KEYS_ENTER || key == ' ') && now_ms - end_at > 900) {
            new_game();
        }
        return;
    }
    if (mode == VM_QUIT) {
        if (key == 'y' || key == 'Y') {
            if (quit_cb)
                quit_cb();
            return;
        }
        mode = VM_NORMAL;
        side_dirty = true;
        return;
    }
    if (mode == VM_HELP) {
        mode = VM_NORMAL;
        return;
    }
    if (mode == VM_PICK) {
        if (key == KEYS_ESC) {
            mode = VM_NORMAL;
            side_dirty = true;
            return;
        }
        if (key < 'a' || key >= (uint32_t)('a' + INV_MAX))
            return;
        int idx = (int)(key - 'a');
        mode = VM_NORMAL;
        switch (pick_action) {
        case 'q': game_quaff(&G, idx); break;
        case 'r': game_read(&G, idx); break;
        case 'e': game_eat(&G, idx); break;
        case 'w': game_equip(&G, idx); break;
        default:  game_drop(&G, idx); break;
        }
        after_action();
        return;
    }

    notice[0] = '\0';
    int dx, dy;
    bool run;
    game_clear_events(&G);
    if (dir_of(key, &dx, &dy, &run)) {
        int x = G.px, y = G.py, steps = 1;
        if (run)
            steps = game_run(&G, dx, dy);
        else
            game_move(&G, dx, dy);
        if (G.px != x || G.py != y)
            play_steps(steps);
        after_action();
        return;
    }
    switch (key) {
    case KEYS_ESC:
        mode = VM_QUIT;
        break;
    case '.': case '5': case 'z':
        game_rest(&G);
        after_action();
        break;
    case 's':
        game_search(&G);
        after_action();
        break;
    case '>': case '<': case KEYS_ENTER:
        game_stairs(&G);
        after_action();
        break;
    case 'q': case 'r': case 'e': case 'w': case 'd':
        start_pick((char)key);
        side_dirty = true;
        break;
    case 'm':
        sound_on = !sound_on;
        snd_set_on(sound_on);
        conf_save();
        snprintf(notice, sizeof notice, "Sound %s.", sound_on ? "on" : "off");
        break;
    case '?':
        mode = VM_HELP;
        break;
    default:
        break;
    }
}

/* ---- 外から呼ぶ ---- */

void rogue_view_poll(void)
{
    keys_source_poll();
    now_ms = lv_tick_get();
    if (now_ms - last_frame >= FRAME_MS) {
        frame(now_ms - last_frame);
        last_frame = now_ms;
    }
    if (side_dirty)
        render_side();
}

void rogue_view_demo(int depth, int steps)
{
    for (int d = 1; d < depth && d < MAX_DEPTH; d++) {
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++)
                if (G.tile[y][x] == T_DOWN) {
                    G.px = x;
                    G.py = y;
                }
        game_clear_events(&G);
        game_stairs(&G);
    }
    uint32_t r = 12345;
    for (int i = 0; i < steps && G.phase == G_PLAYING; i++) {
        r = r * 1664525u + 1013904223u;
        game_clear_events(&G);
        game_move(&G, (int)((r >> 10) % 3) - 1, (int)((r >> 14) % 3) - 1);
    }
    game_clear_events(&G);
    sync_actors(true);
    cam_snap = true;
    fade_t0 = 0;
    /* 火の粉が湧くように、少し時間を進める */
    for (int i = 0; i < 40; i++) {
        now_ms += FRAME_MS;
        frame(FRAME_MS);
    }
    render_side();
}

void rogue_view_press(uint32_t key)
{
    on_key(key);
    for (int i = 0; i < 8; i++) {
        now_ms += FRAME_MS;
        frame(FRAME_MS);
    }
    if (side_dirty)
        render_side();
}

static void quit_button_cb(lv_event_t *e)
{
    (void)e;
    if (quit_cb)
        quit_cb();
}

void rogue_view_create(lv_obj_t *screen, const char *conf_path, uint32_t seed, void (*quit)(void))
{
    quit_cb = quit;
    if (conf_path)
        snprintf(conf_file, sizeof conf_file, "%s", conf_path);
    best_score = conf_load();
    snd_set_on(sound_on);
    font_init();
    sprites_init();

    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(screen, false);

    side_buf = lv_draw_buf_create(SIDE_W, SCREEN_H, LV_COLOR_FORMAT_XRGB8888, 0);
    map_buf = lv_draw_buf_create(MAPIMG_W, SCREEN_H, LV_COLOR_FORMAT_XRGB8888, 0);
    if (!side_buf || !map_buf) {
        fprintf(stderr, "out of memory for the screen\n");
        exit(1);
    }
    side_img = lv_image_create(screen);
    lv_image_set_src(side_img, side_buf);
    lv_obj_set_pos(side_img, 0, 0);
    map_img = lv_image_create(screen);
    lv_image_set_src(map_img, map_buf);
    lv_obj_set_pos(map_img, SIDE_W, 0);

    /* 終わるボタン（左上）。物理キーの Esc を知らなくても、タッチで終われるように */
    lv_obj_t *quit_btn = lv_button_create(screen);
    lv_obj_set_size(quit_btn, 60, 60);
    lv_obj_align(quit_btn, LV_ALIGN_TOP_LEFT, 10, 8);
    lv_obj_set_style_radius(quit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(quit_btn, lv_color_hex(0x2A2830), 0);
    lv_obj_set_style_bg_opa(quit_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(quit_btn, 0, 0);
    lv_obj_add_event_cb(quit_btn, quit_button_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *quit_x = lv_label_create(quit_btn);
    lv_obj_set_style_text_font(quit_x, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(quit_x, lv_color_hex(0xD8D4CA), 0);
    lv_label_set_text(quit_x, LV_SYMBOL_CLOSE);
    lv_obj_center(quit_x);

    now_ms = lv_tick_get();
    game_new(&G, seed);
    update_ambience();
    shown_phase = G_PLAYING;
    sync_actors(true);
    fade_t0 = now_ms ? now_ms : 1;
    last_frame = now_ms;

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_set_extended(true);
    keys_source_enable(true);
    frame(0);
    render_side();
}
