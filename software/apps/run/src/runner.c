/* skjar-run の中身。runner.h の説明を見ること */
#include "runner.h"

#include <math.h>
#include <string.h>

#define GRAVITY         3600.0f     /* px/s² */
#define JUMP_V          1150.0f     /* 跳ぶ高さは 1150² / (2 × 3600) ≈ 184 px */
#define FAST_FALL_V     -900.0f     /* 空中でかがむと、すぐこの速さで降りる */
#define DUCK_MS         550
#define SPEED_START     640.0f
#define SPEED_MAX       1500.0f
#define SPEED_GAIN      9.0f        /* 1 秒ごとに速くなる量（px/s） */
#define PX_PER_POINT    40.0f
#define GULL_FROM_SCORE 250         /* カモメが出始める点 */
#define STEP_MS         4           /* この刻みで動かす（速くても岩をすり抜けないように） */

/* パフィンの絵の大きさ（run_view.c の絵と合わせる） */
#define PUFFIN_STAND_W  90
#define PUFFIN_STAND_H  85
#define PUFFIN_DUCK_W   110
#define PUFFIN_DUCK_H   50

static const struct {
    int w, h;
    float y;
} ob_info[OB_KINDS] = {
    [OB_ROCK_SMALL] = { 40, 55, 0 },
    [OB_ROCK_TALL]  = { 50, 90, 0 },
    [OB_ROCK_WIDE]  = { 100, 50, 0 },
    [OB_GULL_LOW]   = { 80, 50, 15 },
    [OB_GULL_MID]   = { 80, 50, 58 },
    [OB_GULL_HIGH]  = { 80, 50, 125 },
};

static uint32_t next_rand(runner_t *r)
{
    r->rng = r->rng * 1664525u + 1013904223u;
    return r->rng >> 8;
}

/* 0 以上 1 未満 */
static float rand01(runner_t *r)
{
    return (float)(next_rand(r) & 0xFFFF) / 65536.0f;
}

void runner_ob_size(ob_kind_t kind, int *w, int *h)
{
    *w = ob_info[kind].w;
    *h = ob_info[kind].h;
}

float runner_ob_height(ob_kind_t kind)
{
    return ob_info[kind].y;
}

static bool is_gull(ob_kind_t k)
{
    return k >= OB_GULL_LOW;
}

void runner_init(runner_t *r, uint32_t seed, int hiscore)
{
    memset(r, 0, sizeof *r);
    r->seed = seed;
    r->rng = seed;
    r->hiscore = hiscore;
    r->phase = RUN_READY;
    r->speed = SPEED_START;
}

void runner_start(runner_t *r)
{
    int hi = r->hiscore;
    uint32_t rng = r->rng;
    runner_init(r, r->seed, hi);
    r->rng = rng;                   /* 回ごとに違う並びにする */
    r->phase = RUN_PLAYING;
    r->next_gap = RUN_SCREEN_W - RUN_PUFFIN_X - 200;   /* 最初の岩は画面の右端から */
}

bool runner_in_air(const runner_t *r)
{
    return r->y > 0.0f || r->vy > 0.0f;
}

bool runner_ducking(const runner_t *r)
{
    return r->duck_ms > 0 && !runner_in_air(r);
}

void runner_jump(runner_t *r)
{
    if (r->phase != RUN_PLAYING || runner_in_air(r))
        return;
    r->duck_ms = 0;
    r->vy = JUMP_V;
}

void runner_duck(runner_t *r)
{
    if (r->phase != RUN_PLAYING)
        return;
    r->duck_ms = DUCK_MS;
    if (runner_in_air(r) && r->vy > FAST_FALL_V)
        r->vy = FAST_FALL_V;
}

int runner_score(const runner_t *r)
{
    return (int)(r->dist / PX_PER_POINT);
}

run_box_t runner_puffin_box(const runner_t *r)
{
    run_box_t b;
    if (runner_ducking(r)) {
        b.x = RUN_PUFFIN_X + 6;
        b.w = PUFFIN_DUCK_W - 14;
        b.h = PUFFIN_DUCK_H - 8;
    } else {
        b.x = RUN_PUFFIN_X + 12;
        b.w = PUFFIN_STAND_W - 30;
        b.h = PUFFIN_STAND_H - 7;
    }
    b.y = r->y;
    return b;
}

run_box_t runner_ob_box(const run_ob_t *o)
{
    const int inset = is_gull(o->kind) ? 6 : 4;
    run_box_t b = {
        o->x + inset, ob_info[o->kind].y + inset,
        (float)ob_info[o->kind].w - 2 * inset, (float)ob_info[o->kind].h - 2 * inset,
    };
    if (!is_gull(o->kind))
        b.y = 0;                    /* 岩は地面から */
    return b;
}

static bool overlap(run_box_t a, run_box_t b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static void spawn(runner_t *r)
{
    int slot = -1;
    for (int i = 0; i < RUN_MAX_OB; i++)
        if (!r->ob[i].used) {
            slot = i;
            break;
        }
    if (slot < 0)
        return;

    ob_kind_t kind;
    if (runner_score(r) >= GULL_FROM_SCORE && rand01(r) < 0.3f)
        kind = (ob_kind_t)(OB_GULL_LOW + next_rand(r) % 3);
    else
        kind = (ob_kind_t)(next_rand(r) % 3);
    r->ob[slot] = (run_ob_t){ true, kind, (float)RUN_SCREEN_W };

    /* 次までの間：着地してから考える時間がとれるよう、速さに比例させる */
    r->next_gap = ob_info[kind].w + r->speed * (0.75f + 0.8f * rand01(r)) + 120.0f;
}

static void step(runner_t *r, float dt)
{
    /* パフィン */
    if (runner_in_air(r)) {
        r->vy -= GRAVITY * dt;
        r->y += r->vy * dt;
        if (r->y <= 0.0f) {
            r->y = 0.0f;
            r->vy = 0.0f;
        }
    }
    uint32_t dms = (uint32_t)(dt * 1000.0f + 0.5f);
    if (!runner_in_air(r))
        r->duck_ms = r->duck_ms > dms ? r->duck_ms - dms : 0;

    /* 地面と障害物 */
    float dx = r->speed * dt;
    r->dist += dx;
    r->speed = fminf(SPEED_MAX, r->speed + SPEED_GAIN * dt);
    for (int i = 0; i < RUN_MAX_OB; i++) {
        run_ob_t *o = &r->ob[i];
        if (!o->used)
            continue;
        o->x -= dx * (is_gull(o->kind) ? 1.08f : 1.0f);    /* カモメは自分でも少し飛ぶ */
        if (o->x + ob_info[o->kind].w < 0)
            o->used = false;
    }
    r->next_gap -= dx;
    if (r->next_gap <= 0.0f)
        spawn(r);

    /* 当たり */
    run_box_t p = runner_puffin_box(r);
    for (int i = 0; i < RUN_MAX_OB; i++)
        if (r->ob[i].used && overlap(p, runner_ob_box(&r->ob[i]))) {
            r->phase = RUN_OVER;
            if (runner_score(r) > r->hiscore)
                r->hiscore = runner_score(r);
            return;
        }
}

void runner_update(runner_t *r, uint32_t dt_ms)
{
    if (r->phase != RUN_PLAYING)
        return;
    if (dt_ms > 100)
        dt_ms = 100;                /* 止まっていたあと（窓を動かした等）に、一気に進めない */
    r->rest_ms += dt_ms;
    while (r->rest_ms >= STEP_MS && r->phase == RUN_PLAYING) {
        r->rest_ms -= STEP_MS;
        step(r, STEP_MS / 1000.0f);
    }
}

/* 高さ h に初めて届くまでの時間（跳んでから） */
static float rise_time(float h)
{
    float d = JUMP_V * JUMP_V - 2.0f * GRAVITY * h;
    if (d < 0)
        d = 0;
    return (JUMP_V - sqrtf(d)) / GRAVITY;
}

run_action_t runner_autopilot_decide(const runner_t *r)
{
    if (r->phase != RUN_PLAYING)
        return RUN_ACT_NONE;
    const run_ob_t *next = NULL;
    run_box_t p = runner_puffin_box(r);
    for (int i = 0; i < RUN_MAX_OB; i++) {
        const run_ob_t *o = &r->ob[i];
        if (!o->used)
            continue;
        run_box_t b = runner_ob_box(o);
        if (b.x + b.w < p.x)
            continue;               /* もう通り過ぎた */
        if (o->kind == OB_GULL_HIGH)
            continue;               /* 立っていれば当たらない */
        if (!next || o->x < next->x)
            next = o;
    }
    if (!next)
        return RUN_ACT_NONE;
    run_box_t b = runner_ob_box(next);
    float dx = b.x - (p.x + p.w);
    float v = r->speed * (is_gull(next->kind) ? 1.08f : 1.0f);
    if (next->kind == OB_GULL_MID) {
        if (dx < v * 0.25f && r->duck_ms < 120)
            return RUN_ACT_DUCK;
    } else if (!runner_in_air(r)) {
        /* 跳んで、障害物の上の端より 6 px 高くなったところで、ちょうど前に来るように */
        float top = b.y + b.h + 6.0f;
        /* 呼ばれるのは 1 コマ（16 ms）ごとなので、2 コマ分早めに */
        if (dx <= v * (rise_time(top) + 0.035f))
            return RUN_ACT_JUMP;
    }
    return RUN_ACT_NONE;
}

void runner_autopilot(runner_t *r)
{
    switch (runner_autopilot_decide(r)) {
    case RUN_ACT_JUMP: runner_jump(r); break;
    case RUN_ACT_DUCK: runner_duck(r); break;
    default: break;
    }
}
