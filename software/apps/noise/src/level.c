#include "level.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* IEC 61672-1 の A・C の極（Hz） */
#define F1 20.598997
#define F2 107.65265
#define F3 737.86223
#define F4 12194.217
#define FZ_HP 10.0              /* Z の直流落とし */
/* 高域（F4 の 2 重極と、無限遠の零点 2 つ）は、双一次変換だと 48 kHz では 8 kHz で +0.7 dB、16 kHz で −3 dB ずれる。
 * 代わりに、極を HI_POLE_HZ の 2 重極（z = e^(−2πf/fs)）、零点を z = −HI_ZERO の 1 つにして合わせた
 * （48 kHz で、20 Hz〜16 kHz の式との差が A・C とも 0.03 dB 以内。値は数値で探した） */
#define HI_POLE_HZ 12500.0
#define HI_ZERO 0.28

#define SKIP_S 0.25             /* 重みを変えた直後、フィルタが落ち着くまで捨てる時間 */

static double tau_s(level_time_t t)
{
    return t == LEVEL_SLOW ? 1.0 : 0.125;
}

/* 高域の 2 重極（上の HI_POLE_HZ） */
static double hi_pole(double rate)
{
    return exp(-2.0 * M_PI * HI_POLE_HZ / rate);
}

/* アナログの極（−2πf）を、プリワープして双一次変換した z の極 */
static double pole(double rate, double f)
{
    double k = 2.0 * rate;
    double w = 2.0 * rate * tan(M_PI * f / rate);
    return (k - w) / (k + w);
}

static void set_biquad(level_biquad_t *q, double b0, double b1, double b2, double pa, double pb)
{
    memset(q, 0, sizeof *q);
    q->b0 = b0;
    q->b1 = b1;
    q->b2 = b2;
    q->a1 = -(pa + pb);
    q->a2 = pa * pb;
}

/* 1 段の f Hz での利得（絶対値） */
static double biquad_mag(const level_biquad_t *q, double rate, double f)
{
    double w = 2.0 * M_PI * f / rate;
    /* z^-1 = cos w − j sin w */
    double c1 = cos(w), s1 = -sin(w), c2 = cos(2 * w), s2 = -sin(2 * w);
    double nr = q->b0 + q->b1 * c1 + q->b2 * c2, ni = q->b1 * s1 + q->b2 * s2;
    double dr = 1.0 + q->a1 * c1 + q->a2 * c2, di = q->a1 * s1 + q->a2 * s2;
    return sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
}

static double cascade_mag(const level_t *lv, double f)
{
    double m = 1.0;
    for (int i = 0; i < lv->nbq; i++)
        m *= biquad_mag(&lv->bq[i], lv->rate, f);
    return m;
}

static void start_over(level_t *lv)
{
    lv->settle = (uint32_t)(SKIP_S * lv->rate);
    lv->warm = 0;
    lv->ms = 0.0;
    level_reset(lv);
}

void level_init(level_t *lv, double rate, double offset_db)
{
    memset(lv, 0, sizeof *lv);
    lv->rate = rate;
    lv->offset = offset_db;
    lv->time = LEVEL_FAST;
    lv->alpha = 1.0 - exp(-1.0 / (tau_s(lv->time) * rate));
    level_set_weight(lv, LEVEL_A);
}

void level_set_weight(level_t *lv, level_weight_t w)
{
    double r = lv->rate;
    lv->weight = w;
    switch (w) {
    case LEVEL_A:
        /* 0 Hz に零点 4 つ（z = 1）。極は F1 が 2 重、F2、F3。高域は上の HI_* */
        set_biquad(&lv->bq[0], 1, -2, 1, pole(r, F1), pole(r, F1));
        set_biquad(&lv->bq[1], 1, -2, 1, pole(r, F2), pole(r, F3));
        set_biquad(&lv->bq[2], 1, HI_ZERO, 0, hi_pole(r), hi_pole(r));
        lv->nbq = 3;
        break;
    case LEVEL_C:
        set_biquad(&lv->bq[0], 1, -2, 1, pole(r, F1), pole(r, F1));
        set_biquad(&lv->bq[1], 1, HI_ZERO, 0, hi_pole(r), hi_pole(r));
        lv->nbq = 2;
        break;
    default:
        lv->weight = LEVEL_Z;
        set_biquad(&lv->bq[0], 1, -1, 0, pole(r, FZ_HP), 0.0);
        lv->nbq = 1;
        break;
    }
    lv->gain = 1.0;
    lv->gain = 1.0 / cascade_mag(lv, 1000.0);
    start_over(lv);
}

void level_set_time(level_t *lv, level_time_t t)
{
    lv->time = t == LEVEL_SLOW ? LEVEL_SLOW : LEVEL_FAST;
    lv->alpha = 1.0 - exp(-1.0 / (tau_s(lv->time) * lv->rate));
    level_reset(lv);
}

void level_reset(level_t *lv)
{
    lv->sum = 0.0;
    lv->count = 0;
    lv->max_ms = -1.0;
    lv->min_ms = -1.0;
}

void level_feed(level_t *lv, const int16_t *x, int n)
{
    uint64_t warm_len = (uint64_t)(tau_s(lv->time) * lv->rate);
    for (int i = 0; i < n; i++) {
        double v = x[i] / 32768.0;
        for (int k = 0; k < lv->nbq; k++) {
            level_biquad_t *q = &lv->bq[k];
            double y = q->b0 * v + q->b1 * q->x1 + q->b2 * q->x2 - q->a1 * q->y1 - q->a2 * q->y2;
            q->x2 = q->x1;
            q->x1 = v;
            q->y2 = q->y1;
            q->y1 = y;
            v = y;
        }
        if (lv->settle > 0) {
            lv->settle--;
            continue;
        }
        double sq = v * lv->gain;
        sq *= sq;
        /* 始めの τ の間は、ただの平均にする（0 から指数平均で上がってくるのを待たない） */
        lv->sum += sq;
        lv->count++;
        lv->slice_sum += sq;
        lv->slice_count++;
        if (lv->warm < warm_len) {
            /* その間は、最大・最小に数えない（数サンプルの平均は、まだ揺れが大きい） */
            lv->warm++;
            double a = 1.0 / (double)lv->warm;
            lv->ms += (a > lv->alpha ? a : lv->alpha) * (sq - lv->ms);
            continue;
        }
        lv->ms += lv->alpha * (sq - lv->ms);
        if (lv->max_ms < 0.0 || lv->ms > lv->max_ms)
            lv->max_ms = lv->ms;
        if (lv->min_ms < 0.0 || lv->ms < lv->min_ms)
            lv->min_ms = lv->ms;
    }
}

double level_ms_to_db(const level_t *lv, double ms)
{
    /* 最大の振幅の正弦波（2 乗の平均 0.5）が 0 dBFS */
    if (ms <= 1e-20)
        return LEVEL_FLOOR_DB;
    double db = 10.0 * log10(2.0 * ms) + lv->offset;
    return db < LEVEL_FLOOR_DB ? LEVEL_FLOOR_DB : db;
}

double level_now_db(const level_t *lv)
{
    return level_ms_to_db(lv, lv->ms);
}

double level_leq_db(const level_t *lv)
{
    return lv->count ? level_ms_to_db(lv, lv->sum / (double)lv->count) : -1.0;
}

double level_max_db(const level_t *lv)
{
    return lv->max_ms < 0.0 ? -1.0 : level_ms_to_db(lv, lv->max_ms);
}

double level_min_db(const level_t *lv)
{
    return lv->min_ms < 0.0 ? -1.0 : level_ms_to_db(lv, lv->min_ms);
}

double level_elapsed_s(const level_t *lv)
{
    return (double)lv->count / lv->rate;
}

double level_take_slice_db(level_t *lv)
{
    if (lv->slice_count == 0)
        return -1.0;
    double db = level_ms_to_db(lv, lv->slice_sum / lv->slice_count);
    lv->slice_sum = 0.0;
    lv->slice_count = 0;
    return db;
}

double level_weight_response_db(const level_t *lv, double f)
{
    return 20.0 * log10(cascade_mag(lv, f) * lv->gain);
}

double level_weight_reference_db(level_weight_t w, double f)
{
    double f2 = f * f;
    if (w == LEVEL_A) {
        double ra = F4 * F4 * f2 * f2 /
                    ((f2 + F1 * F1) * sqrt((f2 + F2 * F2) * (f2 + F3 * F3)) * (f2 + F4 * F4));
        return 20.0 * log10(ra) + 2.0;
    }
    if (w == LEVEL_C) {
        double rc = F4 * F4 * f2 / ((f2 + F1 * F1) * (f2 + F4 * F4));
        return 20.0 * log10(rc) + 0.062;
    }
    return 0.0;
}

const char *level_weight_name(level_weight_t w)
{
    return w == LEVEL_A ? "A" : w == LEVEL_C ? "C" : "Z";
}

const char *level_time_name(level_time_t t)
{
    return t == LEVEL_SLOW ? "SLOW" : "FAST";
}
