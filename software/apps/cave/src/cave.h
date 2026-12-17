/*
 * skjar-cave の中身（LVGL を使わない）：押している間は上がり、離すと落ちるリボンで洞窟を進む。
 *
 * 座標：y は画面の上からのピクセル（下が正）。横は、進んだ距離 dist を足した「洞窟の中の位置」で持つ
 * （画面の x にあるものの位置は dist + x）。洞窟の天井と床は、CAVE_COL_W ごとの点を直線でつないだ折れ線。
 */
#ifndef SKJAR_CAVE_H
#define SKJAR_CAVE_H

#include <stdbool.h>
#include <stdint.h>

#define CAVE_SCREEN_W   1920
#define CAVE_SCREEN_H   480
#define CAVE_SHIP_X     420     /* リボンの先の、画面の x */
#define CAVE_SHIP_R     5       /* 当たり判定の半分の大きさ */
#define CAVE_COL_W      16
#define CAVE_COLS       256     /* 覚えておく点の数（2 のべき乗。画面は 120 個） */
#define CAVE_MAX_BLOCKS 8
#define CAVE_TRAIL      64      /* 覚えておく軌跡の点の数（2 のべき乗） */
#define CAVE_TRAIL_STEP 8       /* 軌跡の点の間（px） */

typedef enum { CAVE_READY, CAVE_PLAYING, CAVE_OVER } cave_phase_t;

typedef struct {
    bool used;
    int x, y, w, h;             /* 左上。x は洞窟の中の位置 */
} cave_block_t;

typedef struct {
    cave_phase_t phase;
    float y, vy;                /* リボンの先の高さと、下向きの速さ（px/s） */
    float speed, dist;
    uint32_t rest_ms;
    uint32_t rng;
    int hiscore;
    float top[CAVE_COLS], bottom[CAVE_COLS];
    float bump[4];              /* 岩のうねり（天井の前と次、床の前と次） */
    int next_col;               /* 次に作る点 */
    float seg_from, seg_to;     /* いま作っている曲がりの、真ん中の高さの始まりと終わり */
    int seg_start, seg_len;     /* 点の番号と数 */
    int next_block;             /* 次の障害物の位置 */
    cave_block_t block[CAVE_MAX_BLOCKS];
    float trail[CAVE_TRAIL];
    int trail_head;             /* 最後に書いた点（位置は trail_head × CAVE_TRAIL_STEP） */
} cave_t;

void cave_init(cave_t *c, uint32_t seed, int hiscore);
void cave_start(cave_t *c);     /* 始める・やり直す */

/* 時間を進める。held：ボタンを押しているか。当たったら phase が CAVE_OVER になる */
void cave_update(cave_t *c, uint32_t dt_ms, bool held);

int cave_score(const cave_t *c);
/* 洞窟の中の位置 x での、天井の下の端と床の上の端 */
float cave_top(const cave_t *c, float x);
float cave_bottom(const cave_t *c, float x);
float cave_trail_y(const cave_t *c, int point);

/* 確認用：ぶつからずに進むには、いま押すべきか（テストと --snapshot で使う） */
bool cave_autopilot(const cave_t *c);

#endif /* SKJAR_CAVE_H */
