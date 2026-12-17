/* skjar-cave の中身。cave.h の説明を見ること */
#include "cave.h"

#include <math.h>
#include <string.h>

#define ACCEL           1000.0f     /* 押している間は上へ、離している間は下へ（px/s²） */
#define VY_MAX          420.0f
#define SPEED_START     460.0f
#define SPEED_MAX       760.0f
#define GAP_START       340.0f      /* 天井と床の間 */
#define GAP_MIN         200.0f
#define HARD_DIST       45000.0f    /* ここまで進むと、いちばん速く、狭くなる */
#define ROOF            44          /* 天井の岩の、いちばん薄いところ（点の字をのせる） */
#define FLOOR           456
#define BUMP            18.0f       /* 岩のうねりの大きさ */
#define BUMP_COLS       7           /* うねりの間隔（点の数） */
/* 曲がりの急さの上限。リボンの ACCEL と VY_MAX より小さくして、必ずついていけるようにする */
#define BEND_V          260.0f
#define BEND_A          450.0f
#define BLOCK_W         32
#define BLOCK_H         64
#define BLOCK_PASS      120.0f      /* 障害物の上か下の、広いほうに残すすき間 */
#define FIRST_BLOCK     2800
#define STEP_MS         4
#define PX_PER_POINT    10.0f
#define PI_F            3.14159265f

static float rand01(cave_t *c)
{
    c->rng = c->rng * 1664525u + 1013904223u;
    return (float)((c->rng >> 8) & 0xFFFF) / 65536.0f;
}

static float hardness(float dist)
{
    return dist <= 0.0f ? 0.0f : fminf(1.0f, dist / HARD_DIST);
}

static float speed_at(float dist)
{
    return SPEED_START + (SPEED_MAX - SPEED_START) * hardness(dist);
}

static float gap_at(float dist)
{
    return GAP_START - (GAP_START - GAP_MIN) * hardness(dist);
}

static float edge(const float *h, float x)
{
    float u = x / CAVE_COL_W, f = floorf(u);
    int i = (int)f;
    float a = h[i & (CAVE_COLS - 1)], b = h[(i + 1) & (CAVE_COLS - 1)];
    return a + (b - a) * (u - f);
}

float cave_top(const cave_t *c, float x)    { return edge(c->top, x); }
float cave_bottom(const cave_t *c, float x) { return edge(c->bottom, x); }
float cave_trail_y(const cave_t *c, int p)  { return c->trail[p & (CAVE_TRAIL - 1)]; }
int cave_score(const cave_t *c)             { return (int)(c->dist / PX_PER_POINT); }

/* 次の曲がりを決める（真ん中の高さを、余弦の形で seg_from から seg_to へ動かす） */
static void next_segment(cave_t *c)
{
    float x = (float)c->next_col * CAVE_COL_W, gap = gap_at(x), v = speed_at(x);
    float lo = ROOF + gap / 2, hi = FLOOR - gap / 2;
    c->seg_from = c->seg_to;
    c->seg_to = lo + (hi - lo) * rand01(c);
    float a = fabsf(c->seg_to - c->seg_from);
    float t = fmaxf(PI_F * a / 2 / BEND_V, PI_F * sqrtf(a / 2 / BEND_A));
    t = fmaxf(0.3f, t * (1.0f + 0.6f * rand01(c)));
    c->seg_start = c->next_col;
    c->seg_len = (int)(t * v / CAVE_COL_W) + 1;
}

static void add_block(cave_t *c, int top, int bottom)
{
    int x = c->next_col * CAVE_COL_W;
    if (x < c->next_block)
        return;
    c->next_block = x + (int)(speed_at((float)x) * (1.6f + 1.0f * rand01(c)));
    for (int i = 0; i < CAVE_MAX_BLOCKS; i++) {
        cave_block_t *b = &c->block[i];
        if (b->used)
            continue;
        float narrow = fmaxf(0.0f, (float)(bottom - top - BLOCK_H) - BLOCK_PASS) * rand01(c);
        int y = rand01(c) < 0.5f ? top + (int)narrow : bottom - BLOCK_H - (int)narrow;
        *b = (cave_block_t){ true, x, y, BLOCK_W, BLOCK_H };
        return;
    }
}

/* 画面の右の端の少し先まで洞窟を作る */
static void generate(cave_t *c)
{
    int until = (int)(c->dist + CAVE_SCREEN_W) / CAVE_COL_W + 8;
    while (c->next_col <= until) {
        if (c->next_col >= c->seg_start + c->seg_len)
            next_segment(c);
        float u = (float)(c->next_col - c->seg_start) / c->seg_len;
        float mid = c->seg_from + (c->seg_to - c->seg_from) * (1 - cosf(PI_F * u)) / 2;
        float gap = gap_at((float)c->next_col * CAVE_COL_W);
        /* 岩のうねりは外側にだけ付ける（すき間を狭めない） */
        int k = c->next_col & (CAVE_COLS - 1), phase = (c->next_col + 70) % BUMP_COLS;
        if (phase == 0)
            for (int i = 0; i < 4; i += 2) {
                c->bump[i] = c->bump[i + 1];
                c->bump[i + 1] = BUMP * rand01(c);
            }
        float w = (1 - cosf(PI_F * phase / BUMP_COLS)) / 2;
        float top = mid - gap / 2 - (c->bump[0] + (c->bump[1] - c->bump[0]) * w);
        float bottom = mid + gap / 2 + (c->bump[2] + (c->bump[3] - c->bump[2]) * w);
        c->top[k] = top;
        c->bottom[k] = bottom;
        add_block(c, (int)top, (int)bottom);
        c->next_col++;
    }
}

void cave_init(cave_t *c, uint32_t seed, int hiscore)
{
    memset(c, 0, sizeof *c);
    c->rng = seed;
    c->hiscore = hiscore;
    c->speed = SPEED_START;
    c->y = (ROOF + FLOOR) / 2.0f;
    c->seg_from = c->seg_to = c->y;
    c->next_col = c->seg_start = -16;       /* 画面の左の外も少し */
    c->seg_len = 16 + 1500 / CAVE_COL_W;    /* 初めはまっすぐ */
    c->next_block = FIRST_BLOCK;
    c->trail_head = CAVE_SHIP_X / CAVE_TRAIL_STEP;
    for (int i = 0; i < CAVE_TRAIL; i++)
        c->trail[i] = c->y;
    generate(c);
}

void cave_start(cave_t *c)
{
    /* 最初の 1 回は、いま見えている洞窟のまま始める */
    if (c->phase == CAVE_OVER)
        cave_init(c, c->rng, c->hiscore);
    c->phase = CAVE_PLAYING;
}

static bool hit(const cave_t *c)
{
    float x = c->dist + CAVE_SHIP_X;
    int x0 = (int)x - CAVE_SHIP_R, x1 = (int)x + CAVE_SHIP_R;
    float y0 = c->y - CAVE_SHIP_R, y1 = c->y + CAVE_SHIP_R;
    if (y0 < cave_top(c, x) || y1 > cave_bottom(c, x))
        return true;
    for (int i = 0; i < CAVE_MAX_BLOCKS; i++) {
        const cave_block_t *b = &c->block[i];
        if (b->used && x1 > b->x && x0 < b->x + b->w && y1 > b->y && y0 < b->y + b->h)
            return true;
    }
    return false;
}

static void step(cave_t *c, float dt, bool held)
{
    c->vy += (held ? -ACCEL : ACCEL) * dt;
    c->vy = fmaxf(-VY_MAX, fminf(VY_MAX, c->vy));
    c->y += c->vy * dt;
    c->speed = speed_at(c->dist);
    c->dist += c->speed * dt;

    int head = (int)(c->dist + CAVE_SHIP_X) / CAVE_TRAIL_STEP;
    while (c->trail_head < head) {
        /* 点の位置を通った瞬間の高さに戻す（刻みのずれで、リボンが折れて見えないように） */
        float past = c->dist + CAVE_SHIP_X - (float)(++c->trail_head * CAVE_TRAIL_STEP);
        c->trail[c->trail_head & (CAVE_TRAIL - 1)] = c->y - c->vy * past / c->speed;
    }

    for (int i = 0; i < CAVE_MAX_BLOCKS; i++)
        if (c->block[i].used && c->block[i].x + c->block[i].w < c->dist - 100)
            c->block[i].used = false;
    generate(c);

    if (hit(c)) {
        c->phase = CAVE_OVER;
        if (cave_score(c) > c->hiscore)
            c->hiscore = cave_score(c);
    }
}

void cave_update(cave_t *c, uint32_t dt_ms, bool held)
{
    if (c->phase != CAVE_PLAYING)
        return;
    if (dt_ms > 100)
        dt_ms = 100;                /* 止まっていたあとに、一気に進めない */
    c->rest_ms += dt_ms;
    while (c->rest_ms >= STEP_MS && c->phase == CAVE_PLAYING) {
        c->rest_ms -= STEP_MS;
        step(c, STEP_MS / 1000.0f, held);
    }
}

bool cave_autopilot(const cave_t *c)
{
    float x = c->dist + CAVE_SHIP_X;
    /* 少し先の真ん中をねらう。障害物が近ければ、その広いほうのすき間の真ん中 */
    float ahead = x + c->speed * 0.2f;
    float target = (cave_top(c, ahead) + cave_bottom(c, ahead)) / 2.0f;
    const cave_block_t *next = NULL;
    for (int i = 0; i < CAVE_MAX_BLOCKS; i++) {
        const cave_block_t *b = &c->block[i];
        if (b->used && b->x + b->w + CAVE_SHIP_R >= x && b->x < x + c->speed * 0.9f && (!next || b->x < next->x))
            next = b;
    }
    if (next) {
        float top = cave_top(c, (float)next->x), bottom = cave_bottom(c, (float)next->x);
        bool above = next->y - top > bottom - (next->y + next->h);
        target = above ? (top + next->y) / 2.0f : (next->y + next->h + bottom) / 2.0f;
        /* 障害物までの間の壁にも当たらないように */
        target = fmaxf(target, cave_top(c, ahead) + 30.0f);
        target = fminf(target, cave_bottom(c, ahead) - 30.0f);
    }
    /* いまの速さを打ち消し終えたところの高さで決める */
    return c->y + c->vy * fabsf(c->vy) / (2 * ACCEL) > target;
}
