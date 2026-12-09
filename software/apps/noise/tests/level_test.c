/*
 * level.c のテスト：周波数の重みが IEC 61672 の式と合うか、1 kHz の 94 dB が 94 dB と出るか、
 * Fast と Slow の下がり方、最大・最小・Leq。
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/level.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 48000

static int failures;

static void check(int ok, const char *what, double got, double want, double tol)
{
    if (!ok) {
        printf("FAIL %s: got %.3f, want %.3f +- %.3f\n", what, got, want, tol);
        failures++;
    }
}

static void near(const char *what, double got, double want, double tol)
{
    check(fabs(got - want) <= tol, what, got, want, tol);
}

/* db（dB SPL、offset 120）の hz の正弦波を ms ミリ秒、lv に入れる */
static double phase;

static void feed_sine(level_t *lv, double hz, double db, int ms)
{
    /* 0 dBFS = 振幅 32767 の正弦波 */
    double amp = 32767.0 * pow(10.0, (db - LEVEL_OFFSET_ICS43434) / 20.0);
    int n = RATE * ms / 1000;
    int16_t buf[480];
    while (n > 0) {
        int k = n < 480 ? n : 480;
        for (int i = 0; i < k; i++) {
            buf[i] = (int16_t)lrint(amp * sin(phase));
            phase += 2.0 * M_PI * hz / RATE;
        }
        level_feed(lv, buf, k);
        n -= k;
    }
}

static void feed_silence(level_t *lv, int ms)
{
    int16_t buf[480] = { 0 };
    for (int n = RATE * ms / 1000; n > 0; n -= 480)
        level_feed(lv, buf, n < 480 ? n : 480);
}

static void test_weighting(void)
{
    static const double freqs[] = { 31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 10000, 12500, 16000 };
    level_t lv;
    level_init(&lv, RATE, LEVEL_OFFSET_ICS43434);
    for (int w = LEVEL_A; w <= LEVEL_C; w++) {
        level_set_weight(&lv, (level_weight_t)w);
        for (size_t i = 0; i < sizeof freqs / sizeof freqs[0]; i++) {
            double f = freqs[i];
            double got = level_weight_response_db(&lv, f);
            double want = level_weight_reference_db((level_weight_t)w, f);
            /* クラス 1 の許容差（8 kHz で +1.5 / −2.5 dB など）よりずっと小さく */
            char what[64];
            snprintf(what, sizeof what, "%s-weighting at %.1f Hz", level_weight_name((level_weight_t)w), f);
            near(what, got, want, 0.05);
        }
    }
    /* よく知られた値 */
    level_set_weight(&lv, LEVEL_A);
    near("A at 100 Hz", level_weight_response_db(&lv, 100), -19.1, 0.1);
    near("A at 1 kHz", level_weight_response_db(&lv, 1000), 0.0, 0.01);
    level_set_weight(&lv, LEVEL_Z);
    near("Z at 31.5 Hz", level_weight_response_db(&lv, 31.5), 0.0, 0.5);
    near("Z at 8 kHz", level_weight_response_db(&lv, 8000), 0.0, 0.05);
}

static void test_calibration(void)
{
    level_t lv;
    level_init(&lv, RATE, LEVEL_OFFSET_ICS43434);
    for (int w = LEVEL_A; w < LEVEL_WEIGHTS; w++) {
        level_set_weight(&lv, (level_weight_t)w);
        feed_sine(&lv, 1000, 94.0, 1500);
        char what[64];
        snprintf(what, sizeof what, "94 dB at 1 kHz, %s now", level_weight_name((level_weight_t)w));
        near(what, level_now_db(&lv), 94.0, 0.1);
        snprintf(what, sizeof what, "94 dB at 1 kHz, %s Leq", level_weight_name((level_weight_t)w));
        near(what, level_leq_db(&lv), 94.0, 0.05);
    }
    level_set_weight(&lv, LEVEL_A);
    feed_sine(&lv, 100, 94.0, 1500);
    near("94 dB at 100 Hz, A", level_now_db(&lv), 94.0 - 19.1, 0.2);
    /* 静かなところ：40 dB */
    feed_sine(&lv, 1000, 40.0, 1500);
    near("40 dB at 1 kHz, A", level_now_db(&lv), 40.0, 0.3);
}

static void test_time_weighting(void)
{
    level_t lv;
    level_init(&lv, RATE, LEVEL_OFFSET_ICS43434);
    /* Fast：τ = 125 ms なので、0.5 秒で 10·log10(e^−4) = −17.4 dB 下がる（34.7 dB/s） */
    feed_sine(&lv, 1000, 94.0, 1500);
    double top = level_now_db(&lv);
    feed_silence(&lv, 500);
    near("Fast decay in 0.5 s", top - level_now_db(&lv), 17.37, 0.5);

    level_set_time(&lv, LEVEL_SLOW);
    feed_sine(&lv, 1000, 94.0, 6000);
    top = level_now_db(&lv);
    feed_silence(&lv, 500);
    near("Slow decay in 0.5 s", top - level_now_db(&lv), 2.17, 0.2);

    /* 始めは、0 から上がってくるのを待たない（重みを変えた直後でも、0.4 秒でほぼ出る） */
    level_set_weight(&lv, LEVEL_A);
    feed_sine(&lv, 1000, 70.0, 400);
    near("Slow start", level_now_db(&lv), 70.0, 0.5);
}

static void test_stats(void)
{
    level_t lv;
    level_init(&lv, RATE, LEVEL_OFFSET_ICS43434);
    /* 測り始め：最小が、始めの数サンプル（0 に近い）にならない */
    feed_sine(&lv, 1000, 60.0, 1000);
    near("min right after start", level_min_db(&lv), 60.0, 0.3);
    feed_sine(&lv, 1000, 94.0, 1000);
    level_reset(&lv);
    near("elapsed after reset", level_elapsed_s(&lv), 0.0, 1e-9);
    check(level_max_db(&lv) < 0, "no max after reset", level_max_db(&lv), -1, 0);
    feed_sine(&lv, 1000, 94.0, 1000);
    feed_sine(&lv, 1000, 74.0, 1000);
    near("max", level_max_db(&lv), 94.0, 0.1);
    near("min", level_min_db(&lv), 74.0, 0.3);
    near("Leq", level_leq_db(&lv), 10.0 * log10((pow(10, 9.4) + pow(10, 7.4)) / 2), 0.1);
    near("elapsed", level_elapsed_s(&lv), 2.0, 0.001);
    double s = level_take_slice_db(&lv);
    check(s > 0, "slice", s, 1, 0);
    check(level_take_slice_db(&lv) < 0, "empty slice", 0, -1, 0);

    /* 何も入らなければ、いちばん下の値 */
    level_init(&lv, RATE, LEVEL_OFFSET_ICS43434);
    feed_silence(&lv, 500);
    near("silence floor", level_take_slice_db(&lv), LEVEL_FLOOR_DB, 0.001);
    near("silence now", level_now_db(&lv), LEVEL_FLOOR_DB, 0.001);
}

int main(void)
{
    test_weighting();
    test_calibration();
    test_time_weighting();
    test_stats();
    if (failures) {
        printf("level: %d failure(s)\n", failures);
        return 1;
    }
    printf("level: ok\n");
    return 0;
}
