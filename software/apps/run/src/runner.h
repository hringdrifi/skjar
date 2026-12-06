/*
 * skjar-run の中身（LVGL を使わない）：パフィンが走り、岩を跳び越え、カモメの下をくぐる。
 *
 * 座標：x は画面の左からのピクセル、y は地面からの高さ（上が正）。時間は ms。
 * キーは押したときしか届かない（keys_source.c）ので、跳ぶ高さは 1 つで、かがむのは 1 回押すと決まった時間だけ。
 */
#ifndef SKJAR_RUNNER_H
#define SKJAR_RUNNER_H

#include <stdbool.h>
#include <stdint.h>

#define RUN_PUFFIN_X    220     /* パフィンの左端 */
#define RUN_MAX_OB      8
#define RUN_SCREEN_W    1920

typedef enum { RUN_READY, RUN_PLAYING, RUN_OVER } run_phase_t;

typedef enum {
    OB_ROCK_SMALL,
    OB_ROCK_TALL,
    OB_ROCK_WIDE,
    OB_GULL_LOW,    /* 跳び越える */
    OB_GULL_MID,    /* かがんでくぐる（跳んでもよい） */
    OB_GULL_HIGH,   /* 立ったまま通れる。跳ぶと当たる */
    OB_KINDS
} ob_kind_t;

typedef struct {
    float x, y, w, h;   /* 左下が (x, y) */
} run_box_t;

typedef struct {
    bool used;
    ob_kind_t kind;
    float x;            /* 左端 */
} run_ob_t;

typedef struct {
    run_phase_t phase;
    float y, vy;        /* パフィンの足の高さと、上向きの速さ（px/s） */
    uint32_t duck_ms;   /* 残りのかがむ時間 */
    float speed;        /* 地面の流れる速さ（px/s） */
    float dist;         /* 走った距離（px） */
    float next_gap;     /* 次の障害物までの間（px） */
    uint32_t rest_ms;   /* 1 ms 未満の端数をためる（substep 用） */
    uint32_t rng;
    uint32_t seed;
    int hiscore;
    run_ob_t ob[RUN_MAX_OB];
} runner_t;

void runner_init(runner_t *r, uint32_t seed, int hiscore);

/* 始める・やり直す（READY か OVER から PLAYING へ） */
void runner_start(runner_t *r);

/* 跳ぶ（地面にいるときだけ。かがんでいたらやめて跳ぶ） */
void runner_jump(runner_t *r);

/* かがむ（決まった時間）。空中なら急いで降りて、着いたらかがむ */
void runner_duck(runner_t *r);

/* 時間を進める。当たったら phase が RUN_OVER になる */
void runner_update(runner_t *r, uint32_t dt_ms);

bool runner_ducking(const runner_t *r);
bool runner_in_air(const runner_t *r);
int runner_score(const runner_t *r);

/* 当たり判定の箱（絵より少し小さい） */
run_box_t runner_puffin_box(const runner_t *r);
run_box_t runner_ob_box(const run_ob_t *o);

/* 絵の大きさ（px）。障害物の絵の左下を (x, 地面からの高さ) に置く */
void runner_ob_size(ob_kind_t kind, int *w, int *h);
float runner_ob_height(ob_kind_t kind);   /* 地面からの高さ（カモメだけ 0 でない） */

/* 確認用：次の障害物を見て、跳ぶかかがむ（テストと --snapshot で使う） */
void runner_autopilot(runner_t *r);

/* 上の判断だけ（動かさない）。--record で、キーを押したことにして動かすのに使う */
typedef enum { RUN_ACT_NONE, RUN_ACT_JUMP, RUN_ACT_DUCK } run_action_t;
run_action_t runner_autopilot_decide(const runner_t *r);

#endif /* SKJAR_RUNNER_H */
