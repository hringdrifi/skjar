#include "cat_sound.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#define GETPID() _getpid()
#else
#include <unistd.h>
#define GETPID() getpid()
#endif

#define RATE 22050
#define PI_F 3.14159265f

static char meow_paths[CAT_MEOW_COUNT][512];
static char hiss_path[512];
static bool ready;

/* 鳴き声ごとの高さ（Hz）と長さ（秒） */
static const float MEOW_PITCH[CAT_MEOW_COUNT] = { 620, 520, 780, 680, 460 };
static const float MEOW_LEN[CAT_MEOW_COUNT]   = { 0.55f, 0.70f, 0.40f, 0.50f, 0.85f };

static uint32_t noise_state = 12345u;

static float noise(void)
{
    noise_state = noise_state * 1664525u + 1013904223u;
    return (float)(noise_state >> 8) / 8388608.0f - 1.0f;   /* −1〜1 */
}

static float smoothstep(float a, float b, float x)
{
    float t = (x - a) / (b - a);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return t * t * (3 - 2 * t);
}

static float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* 口の形の山（フォルマント）。u は 0〜1 の進み。イ → ア → ウ */
static void formants(float u, float *f1, float *f2)
{
    if (u < 0.25f) {
        float t = smoothstep(0, 0.25f, u);
        *f1 = lerp(350, 900, t);
        *f2 = lerp(2400, 1550, t);
    } else if (u < 0.6f) {
        *f1 = 900;
        *f2 = 1550;
    } else {
        float t = smoothstep(0.6f, 1.0f, u);
        *f1 = lerp(900, 420, t);
        *f2 = lerp(1550, 850, t);
    }
}

static float peak(float f, float center, float width)
{
    float d = (f - center) / width;
    return expf(-d * d);
}

#define MAX_HARM 40

static float *synth_meow(float pitch, float len, int *count)
{
    int n = (int)(len * RATE);
    float *out = calloc((size_t)n, sizeof *out);
    if (!out)
        return NULL;
    float phase[MAX_HARM] = { 0 };
    float peak_abs = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / RATE;
        float u = (float)i / n;
        /* 高さ：少し上がってから下がる。軽いビブラート */
        float f0 = pitch * (0.80f + 0.36f * expf(-(u - 0.3f) * (u - 0.3f) / 0.045f) - 0.12f * u);
        f0 *= 1.0f + 0.015f * sinf(2 * PI_F * 6.0f * t);
        float f1, f2;
        formants(u, &f1, &f2);

        float s = 0;
        for (int k = 1; k <= MAX_HARM; k++) {
            float f = f0 * k;
            if (f > 9500)
                break;
            float a = 1.0f * peak(f, f1, 260) + 0.7f * peak(f, f2, 320) + 0.25f * peak(f, 3000, 500) + 0.06f / k;
            phase[k - 1] += 2 * PI_F * f / RATE;
            if (phase[k - 1] > 2 * PI_F)
                phase[k - 1] -= 2 * PI_F;
            s += a * sinf(phase[k - 1]);
        }
        s += 0.02f * noise();       /* 息 */

        /* 音の出だしと終わり */
        float env = smoothstep(0, 0.06f, u) * (1.0f - smoothstep(0.62f, 1.0f, u));
        out[i] = s * env;
        if (fabsf(out[i]) > peak_abs)
            peak_abs = fabsf(out[i]);
    }
    for (int i = 0; i < n && peak_abs > 0; i++)
        out[i] *= 0.8f / peak_abs;
    *count = n;
    return out;
}

static float *synth_hiss(int *count)
{
    float len = 0.85f;
    int n = (int)(len * RATE);
    float *out = calloc((size_t)n, sizeof *out);
    if (!out)
        return NULL;
    float prev = 0, lp = 0, peak_abs = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / RATE;
        float u = (float)i / n;
        float x = noise();
        float hp = x - 0.97f * prev;    /* 低い音を削る */
        prev = x;
        lp += 0.55f * (hp - lp);        /* いちばん高い音を少し丸める */
        float env = smoothstep(0, 0.02f, u) * (1.0f - smoothstep(0.45f, 1.0f, u));
        env *= 1.0f + 0.22f * sinf(2 * PI_F * 19.0f * t);   /* 息の揺れ */
        out[i] = lp * env;
        if (fabsf(out[i]) > peak_abs)
            peak_abs = fabsf(out[i]);
    }
    for (int i = 0; i < n && peak_abs > 0; i++)
        out[i] *= 0.75f / peak_abs;
    *count = n;
    return out;
}

static void put_le(unsigned char *p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

static bool write_wav(const char *path, const float *s, int n)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    unsigned char h[44];
    memcpy(h, "RIFF", 4);
    put_le(h + 4, 36 + (uint32_t)n * 2, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);
    put_le(h + 20, 1, 2);           /* PCM */
    put_le(h + 22, 1, 2);           /* モノラル */
    put_le(h + 24, RATE, 4);
    put_le(h + 28, RATE * 2, 4);
    put_le(h + 32, 2, 2);
    put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, (uint32_t)n * 2, 4);
    bool ok = fwrite(h, 1, sizeof h, f) == sizeof h;
    for (int i = 0; i < n && ok; i++) {
        float v = s[i] < -1 ? -1 : s[i] > 1 ? 1 : s[i];
        unsigned char b[2];
        put_le(b, (uint32_t)(int16_t)(v * 32767), 2);
        ok = fwrite(b, 1, 2, f) == 2;
    }
    return fclose(f) == 0 && ok;
}

bool cat_sound_write(const char *path, const char *kind)
{
    int n = 0;
    float *s = NULL;
    if (strcmp(kind, "hiss") == 0) {
        s = synth_hiss(&n);
    } else if (strncmp(kind, "meow", 4) == 0) {
        int v = atoi(kind + 4);
        if (v < 0 || v >= CAT_MEOW_COUNT)
            return false;
        s = synth_meow(MEOW_PITCH[v], MEOW_LEN[v], &n);
    }
    if (!s)
        return false;
    bool ok = write_wav(path, s, n);
    free(s);
    return ok;
}

static void temp_dir(char *out, size_t size)
{
#if defined(_WIN32)
    DWORD n = GetTempPathA((DWORD)size, out);
    if (n == 0 || n >= size)
        snprintf(out, size, ".\\");
#else
    const char *d = getenv("TMPDIR");
    snprintf(out, size, "%s/", d && *d ? d : "/tmp");
#endif
}

bool cat_sound_init(void)
{
    char dir[400];
    temp_dir(dir, sizeof dir);
    int pid = (int)GETPID();
    ready = true;
    for (int v = 0; v < CAT_MEOW_COUNT && ready; v++) {
        char kind[8];
        snprintf(kind, sizeof kind, "meow%d", v);
        snprintf(meow_paths[v], sizeof meow_paths[v], "%sskjar-neko-%d-%s.wav", dir, pid, kind);
        ready = cat_sound_write(meow_paths[v], kind);
    }
    snprintf(hiss_path, sizeof hiss_path, "%sskjar-neko-%d-hiss.wav", dir, pid);
    if (ready)
        ready = cat_sound_write(hiss_path, "hiss");
    if (!ready) {
        fprintf(stderr, "neko: cannot write the sounds in %s, running silent\n", dir);
        cat_sound_cleanup();
    }
    return ready;
}

void cat_sound_meow(int variant)
{
    if (ready && variant >= 0 && variant < CAT_MEOW_COUNT)
        platform_audio_play(meow_paths[variant]);
}

void cat_sound_hiss(void)
{
    if (ready)
        platform_audio_play(hiss_path);
}

void cat_sound_cleanup(void)
{
    platform_audio_stop();
    for (int v = 0; v < CAT_MEOW_COUNT; v++) {
        if (meow_paths[v][0])
            remove(meow_paths[v]);
    }
    if (hiss_path[0])
        remove(hiss_path);
    ready = false;
}
