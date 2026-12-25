#include "keysound.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

#if defined(_WIN32)
#include <process.h>
#define GETPID() _getpid()
#else
#include <unistd.h>
#define GETPID() getpid()
#endif

#define PI 3.14159265f
#define KEY_MS 110
#define ENTER_MS 900
#define CHIME_MS 1800
#define MAX_SAMPLES (KEYSOUND_RATE * CHIME_MS / 1000)

/* 決まった乱数（何度作っても同じ音になる） */
static uint32_t rng_state;

static float noise(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return (float)(int32_t)rng_state / 2147483648.0f;
}

/* 音の種類。どれも、澄んだ高い音（正弦波）は使わない（空き缶を叩いたように聞こえる）。
 * 雑音を帯域で切り出した短い破裂（活字が当たる音）3 つと、低い打音（胴鳴り）1 つを重ねる */
typedef struct {
    struct { float freq, q, tau, gain; } band[3];
    float thud_freq, thud_tau, thud_gain;
    float back_gain;    /* キーが戻るときの小さな音の大きさ */
} style_t;

static const style_t styles[KEYSOUND_STYLES] = {
    /* Clack：中くらい。標準的な打鍵 */
    { { { 1200, 1.6f, 0.009f, 0.8f }, { 2900, 1.3f, 0.006f, 0.7f }, { 6500, 1.0f, 0.003f, 0.5f } },
      150, 0.018f, 0.9f, 0.22f },
    /* Thock：低くて重い。机に置いた大きな機械 */
    { { { 650, 1.5f, 0.014f, 1.0f }, { 1700, 1.3f, 0.008f, 0.6f }, { 4200, 1.0f, 0.003f, 0.3f } },
      110, 0.028f, 1.3f, 0.18f },
    /* Snap：高くて乾いた短い音。軽い携帯型 */
    { { { 2100, 1.4f, 0.005f, 0.8f }, { 4600, 1.2f, 0.0035f, 0.8f }, { 8000, 1.0f, 0.002f, 0.5f } },
      190, 0.010f, 0.5f, 0.28f },
};

/* 雑音を 2 次の帯域フィルター（中心 freq、鋭さ q）に通し、時定数 tau で消えていく破裂にして足す */
static void add_band(float *buf, size_t n, size_t at, float freq, float q, float tau, float gain)
{
    float w = 2 * PI * freq / KEYSOUND_RATE;
    float alpha = sinf(w) / (2 * q);
    float b0 = alpha, a0 = 1 + alpha, a1 = -2 * cosf(w), a2 = 1 - alpha;
    float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    gain /= sqrtf(alpha);       /* 帯域が違っても、だいたい同じ大きさに聞こえるように */
    for (size_t i = at; i < n; i++) {
        float t = (float)(i - at) / KEYSOUND_RATE;
        if (t > tau * 9)
            break;
        float x = noise();
        float y = (b0 * x - b0 * x2 - a1 * y1 - a2 * y2) / a0;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        buf[i] += gain * y * expf(-t / tau);
    }
}

/* 1 回の打撃 */
static void add_hit(float *buf, size_t n, size_t at, const style_t *st, float gain, float pitch)
{
    for (int b = 0; b < 3; b++)
        add_band(buf, n, at, st->band[b].freq * pitch, st->band[b].q, st->band[b].tau, st->band[b].gain * gain);
    for (size_t i = at; i < n; i++) {
        float t = (float)(i - at) / KEYSOUND_RATE;
        if (t > st->thud_tau * 9)
            break;
        buf[i] += gain * st->thud_gain * sinf(2 * PI * st->thud_freq * pitch * t) * expf(-t / st->thud_tau);
    }
}

/* ベル：基音と、鐘らしい（整数倍でない）上の音。ring は余韻の長さ（1 で行の終わりのベル） */
static void add_bell(float *buf, size_t n, size_t at, float ring)
{
    for (size_t i = at; i < n; i++) {
        float t = (float)(i - at) / KEYSOUND_RATE;
        buf[i] += sinf(2 * PI * 2093 * t) * expf(-t / (0.22f * ring)) * 1.0f
                + sinf(2 * PI * 2093 * 2.76f * t) * expf(-t / (0.10f * ring)) * 0.4f
                + sinf(2 * PI * 2093 * 5.4f * t) * expf(-t / (0.04f * ring)) * 0.2f;
    }
}

/* 終わりの 5 ms は 0 へ下げて（切れ目でプチッと鳴らないように）、山の高さを peak_target にそろえて out に入れる */
static void finish(float *buf, size_t n, float peak_target, int16_t *out)
{
    size_t fade = (size_t)KEYSOUND_RATE * 5 / 1000;
    float peak = 0;
    for (size_t i = 0; i < n; i++) {
        if (n - i <= fade)
            buf[i] *= (float)(n - 1 - i) / (float)fade;
        if (fabsf(buf[i]) > peak)
            peak = fabsf(buf[i]);
    }
    float scale = peak > 0 ? peak_target * 32767.0f / peak : 0;
    for (size_t i = 0; i < n; i++)
        out[i] = (int16_t)lrintf(buf[i] * scale);
}

size_t keysound_render(int style, int variant, int16_t *out, size_t max)
{
    static float buf[MAX_SAMPLES];
    if (style < 0 || style >= KEYSOUND_STYLES)
        style = 0;
    const style_t *st = &styles[style];
    bool enter = variant < 0;
    size_t n = (size_t)KEYSOUND_RATE * (enter ? ENTER_MS : KEY_MS) / 1000;
    if (n > max)
        n = max;
    memset(buf, 0, n * sizeof buf[0]);
    rng_state = 0x5EED0000u + (uint32_t)(variant + 1) * 7919u;
    float peak_target;
    if (enter) {
        add_hit(buf, n, 0, st, 1.0f, 0.85f);
        add_bell(buf, n, (size_t)KEYSOUND_RATE * 30 / 1000, 1.0f);
        peak_target = 0.6f;
    } else {
        /* 種類ごとに、高さと、キーが戻るときの小さな音の位置を少し変える */
        static const float pitch[KEYSOUND_VARIANTS] = { 1.00f, 0.93f, 1.07f, 0.97f };
        static const int back_ms[KEYSOUND_VARIANTS] = { 58, 66, 52, 62 };
        int v = variant % KEYSOUND_VARIANTS;
        add_hit(buf, n, 0, st, 1.0f, pitch[v]);
        add_hit(buf, n, (size_t)KEYSOUND_RATE * (size_t)back_ms[v] / 1000, st, st->back_gain, pitch[v] * 1.25f);
        peak_target = 0.8f;
    }
    finish(buf, n, peak_target, out);
    return n;
}

size_t keysound_render_chime(int16_t *out, size_t max)
{
    static float buf[MAX_SAMPLES];
    size_t n = MAX_SAMPLES < max ? MAX_SAMPLES : max;
    memset(buf, 0, n * sizeof buf[0]);
    add_bell(buf, n, 0, 2.0f);
    finish(buf, n, 0.6f, out);
    return n;
}

static void put_le(uint8_t *p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static bool write_wav(const char *path, const int16_t *samples, size_t n)
{
    uint8_t h[44];
    uint32_t data = (uint32_t)n * 2;
    memcpy(h, "RIFF", 4);
    put_le(h + 4, 36 + data, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);
    put_le(h + 20, 1, 2);                   /* PCM */
    put_le(h + 22, 1, 2);                   /* モノラル */
    put_le(h + 24, KEYSOUND_RATE, 4);
    put_le(h + 28, KEYSOUND_RATE * 2, 4);
    put_le(h + 32, 2, 2);
    put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, data, 4);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(h, 1, sizeof h, f) == sizeof h;
    for (size_t i = 0; i < n && ok; i++) {
        uint8_t s[2];
        put_le(s, (uint16_t)samples[i], 2);
        ok = fwrite(s, 1, 2, f) == 2;
    }
    return fclose(f) == 0 && ok;
}

static char key_paths[KEYSOUND_STYLES][KEYSOUND_VARIANTS][600];
static char enter_paths[KEYSOUND_STYLES][600];
static char chime_path[600];
static bool ready;
static int style_now;
static int last_variant = -1;
static uint32_t pick_state = 12345;

bool keysound_init(void)
{
    static int16_t samples[MAX_SAMPLES];
    const char *dir = platform_temp_dir();
    int pid = (int)GETPID();
    ready = true;
    for (int s = 0; s < KEYSOUND_STYLES && ready; s++) {
        for (int v = 0; v < KEYSOUND_VARIANTS && ready; v++) {
            snprintf(key_paths[s][v], sizeof key_paths[s][v], "%s/skjar-ui-%d-key%d%d.wav", dir, pid, s, v);
            ready = write_wav(key_paths[s][v], samples, keysound_render(s, v, samples, MAX_SAMPLES));
        }
        snprintf(enter_paths[s], sizeof enter_paths[s], "%s/skjar-ui-%d-enter%d.wav", dir, pid, s);
        if (ready)
            ready = write_wav(enter_paths[s], samples, keysound_render(s, -1, samples, MAX_SAMPLES));
    }
    snprintf(chime_path, sizeof chime_path, "%s/skjar-ui-%d-chime.wav", dir, pid);
    if (ready)
        ready = write_wav(chime_path, samples, keysound_render_chime(samples, MAX_SAMPLES));
    if (!ready) {
        fprintf(stderr, "keysound: cannot write the sounds in %s, key sound and chime are off\n", dir);
        keysound_cleanup();
    }
    return ready;
}

void keysound_cleanup(void)
{
    for (int s = 0; s < KEYSOUND_STYLES; s++) {
        for (int v = 0; v < KEYSOUND_VARIANTS; v++)
            if (key_paths[s][v][0])
                remove(key_paths[s][v]);
        if (enter_paths[s][0])
            remove(enter_paths[s]);
    }
    if (chime_path[0])
        remove(chime_path);
    ready = false;
}

void keysound_set_style(int style)
{
    if (style >= 0 && style < KEYSOUND_STYLES)
        style_now = style;
}

void keysound_key(void)
{
    if (!ready)
        return;
    /* 前と同じ種類は続けない（同じ音が並ぶと、機械的に聞こえる） */
    pick_state = pick_state * 1103515245u + 12345u;
    int v = (int)((pick_state >> 16) % (KEYSOUND_VARIANTS - 1));
    if (v >= last_variant && last_variant >= 0)
        v++;
    last_variant = v;
    platform_audio_click(key_paths[style_now][v]);
}

void keysound_enter(void)
{
    if (ready)
        platform_audio_click(enter_paths[style_now]);
}

void keysound_chime(void)
{
    if (ready)
        platform_audio_click(chime_path);
}
