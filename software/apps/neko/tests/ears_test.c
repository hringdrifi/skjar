/* ears.c のテスト：作った音（静かな部屋の雑音、声、手を叩く音、キーの音、大きな音）を聞かせて、
 * 聞き分けた結果を確かめる */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/ears.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE EARS_RATE
#define MAX_SAMPLES (RATE * 8)

static float sig[MAX_SAMPLES];
static int sig_len;
static uint32_t noise_rng = 12345;
static int failures;

static float noise1(void)
{
    noise_rng = noise_rng * 1664525u + 1013904223u;
    return ((float)(noise_rng >> 8) / 8388608.0f) - 1.0f;     /* −1〜1 */
}

static float amp(float dbfs)
{
    return 32768.0f * powf(10.0f, dbfs / 20.0f);
}

/* 全体に、静かな部屋の雑音（−70 dBFS くらい） */
static void start(float seconds)
{
    sig_len = (int)(seconds * RATE);
    for (int i = 0; i < sig_len; i++)
        sig[i] = noise1() * amp(-70.0f) * 1.7f;
}

/* 声：基本の高さ f0（ゆっくり上下する）と倍音。dbfs はおよその大きさ */
static void add_voice(float at, float len, float f0, float dbfs)
{
    int s = (int)(at * RATE), n = (int)(len * RATE);
    double ph = 0.0;
    for (int i = 0; i < n && s + i < sig_len; i++) {
        double t = (double)i / RATE;
        double f = f0 * (1.0 + 0.15 * sin(2.0 * M_PI * 1.5 * t));
        ph += f / RATE;
        double v = 0.0;
        for (int k = 1; k <= 8; k++)
            v += sin(2.0 * M_PI * k * ph) / k;
        float env = (float)fmin(1.0, fmin(t / 0.03, (len - t) / 0.03));
        sig[s + i] += (float)v * env * amp(dbfs) * 0.9f;
    }
}

/* 手を叩く音・キーの音：雑音が急に立ち上がって、tau 秒で消える */
static void add_burst(float at, float dbfs, float tau, float len)
{
    int s = (int)(at * RATE), n = (int)(len * RATE);
    for (int i = 0; i < n && s + i < sig_len; i++)
        sig[s + i] += noise1() * amp(dbfs) * 1.7f * expf(-(float)i / RATE / tau);
}

typedef struct {
    float key_at[64];
    int keys;
    float deaf_at, deaf_len;
} extras_t;

/* 20 ms ずつ聞かせて、聞いた順に events に書く（"call clap" のように） */
static void listen(const extras_t *x, char *events, size_t size)
{
    ears_reset(EARS_LOUD_DBFS_DEFAULT);
    events[0] = 0;
    int16_t buf[960];
    int next_key = 0;
    bool deaf_done = false;
    for (int pos = 0; pos < sig_len; pos += 960) {
        uint32_t now = (uint32_t)((pos + 960) * 1000LL / RATE) + 1000;
        while (x && next_key < x->keys && x->key_at[next_key] * 1000.0f + 1000.0f <= (float)now)
            ears_key((uint32_t)(x->key_at[next_key++] * 1000.0f) + 1000);
        if (x && x->deaf_len > 0 && !deaf_done && x->deaf_at * 1000.0f + 1000.0f <= (float)now) {
            ears_deaf((uint32_t)(x->deaf_at * 1000.0f) + 1000, (uint32_t)(x->deaf_len * 1000.0f));
            deaf_done = true;
        }
        int n = sig_len - pos < 960 ? sig_len - pos : 960;
        for (int i = 0; i < n; i++) {
            float v = sig[pos + i];
            buf[i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
        }
        ears_event_t ev = ears_feed(buf, n, now);
        if (ev != EARS_NONE) {
            if (events[0])
                strncat(events, " ", size - strlen(events) - 1);
            strncat(events, ears_event_name(ev), size - strlen(events) - 1);
        }
    }
}

static void expect(const char *name, const extras_t *x, const char *want)
{
    char got[256];
    listen(x, got, sizeof got);
    if (strcmp(got, want) != 0) {
        printf("FAIL %s: heard \"%s\", want \"%s\"\n", name, got, want);
        failures++;
    } else {
        printf("ok   %s: \"%s\"\n", name, got);
    }
}

int main(void)
{
    start(3.0f);
    expect("quiet room", NULL, "");

    start(3.0f);
    add_voice(1.0f, 0.6f, 220.0f, -45.0f);
    expect("call (high voice)", NULL, "call");

    start(3.0f);
    add_voice(1.0f, 0.6f, 110.0f, -50.0f);
    expect("call (low voice)", NULL, "call");

    start(4.0f);
    add_voice(0.8f, 0.5f, 250.0f, -45.0f);
    add_voice(1.5f, 0.5f, 250.0f, -45.0f);
    add_voice(2.6f, 0.5f, 250.0f, -45.0f);
    expect("three calls, one gap too short", NULL, "call call");

    start(3.0f);
    add_voice(1.0f, 0.12f, 220.0f, -45.0f);
    expect("too short to be a call", NULL, "");

    start(3.0f);
    add_burst(1.0f, -35.0f, 0.012f, 0.15f);
    expect("clap", NULL, "clap");

    start(3.0f);
    add_burst(1.0f, -35.0f, 0.012f, 0.15f);
    add_burst(1.35f, -35.0f, 0.012f, 0.15f);
    expect("two claps", NULL, "clap clap");

    start(3.0f);
    add_burst(1.0f, -12.0f, 0.03f, 0.3f);
    expect("loud bang", NULL, "loud");

    start(3.0f);
    add_voice(1.0f, 0.8f, 300.0f, -20.0f);
    expect("shout", NULL, "loud");

    /* キーの音：打った時刻の前後の短い音は聞かない */
    {
        extras_t x;
        memset(&x, 0, sizeof x);
        start(4.0f);
        for (int i = 0; i < 20; i++) {
            float at = 0.8f + i * 0.13f;
            x.key_at[x.keys++] = at + 0.01f;
            add_burst(at, -38.0f, 0.004f, 0.03f);
            add_burst(at + 0.09f, -44.0f, 0.004f, 0.03f);      /* 離す音 */
        }
        expect("typing", &x, "");
    }

    /* 子猫が鳴いている間（スピーカーの音）は聞かない */
    {
        extras_t x;
        memset(&x, 0, sizeof x);
        x.deaf_at = 0.9f;
        x.deaf_len = 1.0f;
        start(3.0f);
        add_voice(1.0f, 0.6f, 600.0f, -35.0f);
        expect("own meow", &x, "");
    }

    /* 鳴き終わってから呼べば聞く */
    {
        extras_t x;
        memset(&x, 0, sizeof x);
        x.deaf_at = 0.2f;
        x.deaf_len = 0.5f;
        start(3.0f);
        add_voice(1.2f, 0.6f, 220.0f, -45.0f);
        expect("call after own meow", &x, "call");
    }

    /* ずっと鳴っている換気扇のうなり：慣れて、呼ぶ声は聞こえる */
    {
        start(5.0f);
        for (int i = 0; i < sig_len; i++)
            sig[i] += amp(-55.0f) * 1.4f * (float)sin(2.0 * M_PI * 120.0 * i / RATE);
        add_voice(3.0f, 0.6f, 220.0f, -40.0f);
        expect("call over a fan hum", NULL, "call");
    }

    printf(failures ? "ears_test: %d FAILED\n" : "ears_test: all passed\n", failures);
    return failures ? 1 : 0;
}
