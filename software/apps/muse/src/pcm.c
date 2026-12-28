#include "pcm.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TAPS        63
#define STEP        3                   /* 48 kHz → 16 kHz */
#define CUTOFF_HZ   6800.0
#define BLOCK       (PCM_RATE / 50)     /* 20 ms */
#define CAP         (PCM_SECONDS_MAX * PCM_RATE)
#define PI          3.14159265358979323846
#define SILENT_RMS  2.0f                /* これより小さければ、マイクが黙っている（約 −84 dBFS） */
#define TARGET_RMS  6500.0f             /* いちばん大きい 20 ms を、約 −14 dBFS に */
#define GAIN_MAX    125.0f              /* +42 dB */

static float *samples;                  /* 終わったら、同じ場所で int16_t に詰め直す */
static int count, phase, at;
static float taps[TAPS], past[TAPS];
static float dc_in, dc_out;
static float block_sum, loudest, level;
static int block_n;

bool pcm_begin(void)
{
    pcm_free();
    samples = malloc(CAP * sizeof *samples);
    if (!samples)
        return false;
    double sum = 0;
    for (int i = 0; i < TAPS; i++) {
        double x = i - (TAPS - 1) / 2, f = CUTOFF_HZ / 48000.0;
        double v = x == 0 ? 2 * f : sin(2 * PI * f * x) / (PI * x);
        v *= 0.54 - 0.46 * cos(2 * PI * i / (TAPS - 1));
        taps[i] = (float)v;
        sum += v;
    }
    for (int i = 0; i < TAPS; i++)
        taps[i] /= (float)sum;
    memset(past, 0, sizeof past);
    dc_in = dc_out = block_sum = loudest = level = 0;
    count = phase = at = block_n = 0;
    return true;
}

static void add(float v)
{
    samples[count++] = v;
    block_sum += v * v;
    if (++block_n < BLOCK)
        return;
    float rms = sqrtf(block_sum / BLOCK);
    block_sum = 0;
    block_n = 0;
    if (count > 5 * BLOCK && rms > loudest)     /* 初めの 0.1 秒は、直流が抜けるまでの揺れなので見ない */
        loudest = rms;
    /* −70〜−30 dBFS を 0〜1 に。上がるのは速く、下がるのはゆっくり */
    float now = (20.0f * log10f(rms / 32768.0f + 1e-6f) + 70.0f) / 40.0f;
    now = now < 0 ? 0 : now > 1 ? 1 : now;
    level += (now - level) * (now > level ? 0.6f : 0.15f);
}

bool pcm_feed(const int16_t *in, int n)
{
    if (!samples)
        return false;
    for (int i = 0; i < n; i++) {
        if (count == CAP)
            return false;
        float x = in[i];
        dc_out = x - dc_in + 0.995f * dc_out;   /* 約 38 Hz から上を通す */
        dc_in = x;
        past[at] = dc_out;
        at = (at + 1) % TAPS;
        if (++phase < STEP)
            continue;
        phase = 0;
        float v = 0;
        for (int k = 0; k < TAPS; k++)          /* 左右対称なので、古い順でも新しい順でも同じ */
            v += taps[k] * past[(at + k) % TAPS];
        add(v);
    }
    return count < CAP;
}

int pcm_count(void)
{
    return count;
}

float pcm_level(void)
{
    return level;
}

bool pcm_finish(void)
{
    if (!samples || loudest < SILENT_RMS)
        return false;
    float gain = TARGET_RMS / loudest;
    gain = gain < 1 ? 1 : gain > GAIN_MAX ? GAIN_MAX : gain;
    unsigned char *out = (unsigned char *)samples;
    for (int i = 0; i < count; i++) {
        float v = samples[i] * gain;
        int16_t s = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        memcpy(out + (size_t)i * 2, &s, 2);     /* 書く所は、いつも読む所より前 */
    }
    return true;
}

const int16_t *pcm_samples(void)
{
    return (const int16_t *)(const void *)samples;
}

void pcm_free(void)
{
    free(samples);
    samples = NULL;
    count = 0;
}

size_t pcm_base64(const void *data, size_t n, char *out)
{
    static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char *p = data;
    size_t w = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        out[w++] = abc[v >> 18];
        out[w++] = abc[v >> 12 & 63];
        out[w++] = i + 1 < n ? abc[v >> 6 & 63] : '=';
        out[w++] = i + 2 < n ? abc[v & 63] : '=';
    }
    out[w] = '\0';
    return w;
}
