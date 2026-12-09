/*
 * 音の大きさを測る（LVGL を使わない）。マイクの 16 ビットのサンプルから、騒音計と同じやり方で dB を出す。
 *
 * - 周波数の重み（IEC 61672 の A・C・Z）：A と C は IIR（2 次の段を 3 つと 2 つ）。低域の極は、前もって歪ませて
 *   （プリワープ）双一次変換する。高域は双一次変換だとずれるので、数値で合わせた段にする（level.c の HI_*）。
 *   48 kHz で、20 Hz〜16 kHz の式との差は 0.03 dB 以内。
 *   Z は平らだが、直流（マイクのずれ）だけ 10 Hz の高域通過で落とす。
 * - 時間の重み：2 乗した値の指数平均。Fast は τ = 125 ms、Slow は τ = 1 s。
 * - Leq（等価騒音レベル）：最後に消してからの 2 乗の平均。最大・最小は、時間の重みをかけたレベルの最大・最小。
 * - dB SPL ＝ dBFS ＋ offset。dBFS は「最大の振幅の正弦波が 0 dBFS」（AES17。マイクのデータシートと同じ決め方）。
 *   ICS-43434 は 94 dB SPL（1 kHz）で −26 dBFS なので、offset の初期値は 120（LEVEL_OFFSET_ICS43434）。
 */
#ifndef SKJAR_LEVEL_H
#define SKJAR_LEVEL_H

#include <stdbool.h>
#include <stdint.h>

#define LEVEL_OFFSET_ICS43434 120.0
/* これより小さい値は出さない（2 乗の平均が 0 のときなど） */
#define LEVEL_FLOOR_DB 0.0

typedef enum { LEVEL_A, LEVEL_C, LEVEL_Z, LEVEL_WEIGHTS } level_weight_t;
typedef enum { LEVEL_FAST, LEVEL_SLOW, LEVEL_TIMES } level_time_t;

typedef struct {
    double b0, b1, b2, a1, a2;
    double x1, x2, y1, y2;
} level_biquad_t;

typedef struct {
    double rate;
    double offset;              /* dB SPL ＝ dBFS ＋ offset */
    level_weight_t weight;
    level_time_t time;

    level_biquad_t bq[3];
    int nbq;
    double gain;                /* 1 kHz で 0 dB にする係数 */

    double ms;                  /* 時間の重みをかけた 2 乗の平均（フルスケール = 1） */
    double alpha;               /* 1 サンプルごとの指数平均の係数 */
    uint32_t settle;            /* 重みを変えた直後、フィルタが落ち着くまで捨てるサンプルの数 */
    uint64_t warm;              /* そのあと数えたサンプル（始めの τ の間は、指数平均でなくただの平均にする） */

    double sum;                 /* Leq：最後に消してからの 2 乗の和 */
    uint64_t count;
    double max_ms, min_ms;      /* 時間の重みをかけた 2 乗の平均の、最大と最小（なければ < 0） */

    double slice_sum;           /* level_take_slice_db で返す区切り */
    uint32_t slice_count;
} level_t;

void level_init(level_t *lv, double rate, double offset_db);
/* 重みを変える。フィルタと、最大・最小・Leq は初めからにする（重みが混ざると意味がないので） */
void level_set_weight(level_t *lv, level_weight_t w);
void level_set_time(level_t *lv, level_time_t t);
/* 最大・最小・Leq・経過時間を消す（今のレベルはそのまま） */
void level_reset(level_t *lv);

void level_feed(level_t *lv, const int16_t *x, int n);

/* 今のレベル（時間の重みつき） */
double level_now_db(const level_t *lv);
/* Leq・最大・最小。まだなければ −1 */
double level_leq_db(const level_t *lv);
double level_max_db(const level_t *lv);
double level_min_db(const level_t *lv);
/* 最後に消してからの時間（秒） */
double level_elapsed_s(const level_t *lv);
/* 前に呼んでからのサンプルの Leq（グラフの 1 点）。サンプルがなければ −1 */
double level_take_slice_db(level_t *lv);

/* 2 乗の平均（フルスケール = 1）を dB SPL にする */
double level_ms_to_db(const level_t *lv, double ms);
/* 重みのフィルタの、f Hz での利得（dB）。テストと確認用 */
double level_weight_response_db(const level_t *lv, double f);
/* アナログの式（IEC 61672）の A・C の利得（dB）。Z は 0 */
double level_weight_reference_db(level_weight_t w, double f);

const char *level_weight_name(level_weight_t w);    /* "A" "C" "Z" */
const char *level_time_name(level_time_t t);        /* "FAST" "SLOW" */

#endif /* SKJAR_LEVEL_H */
