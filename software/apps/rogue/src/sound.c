/*
 * skjar-rogue の音。説明は sound.h。
 */
#include "sound.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio_out.h"

#define PI2         6.2831853f
#define VOICES      24
#define MAX_FRAMES  (SND_RATE * 5 / 2)
#define ECHO_L      5009            /* こだまの長さ（約 104 ms と 137 ms） */
#define ECHO_R      6571

typedef struct {
    const int16_t *wave;            /* NULL なら空き */
    int len;
    float pos, step;
    float gl, gr;
    int delay;                      /* 鳴り始めるまでのサンプル数 */
} voice_t;

static struct { int16_t *wave; int len; } bank[SND_COUNT];
static voice_t voice[VOICES];
static float echo_l[ECHO_L], echo_r[ECHO_R], damp_l, damp_r;
static int echo_li, echo_ri;
static bool ready, opened;
static float master = 1.0f, master_to = 1.0f;
static float wind, wind_to, fire, fire_to, lava, lava_to;
static uint32_t rng = 0x5EED1234u;

/* -1〜1 */
static float noise(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float)(int32_t)rng * (1.0f / 2147483648.0f);
}

static float unit(void)
{
    return noise() * 0.5f + 0.5f;
}

/* ---- 波形の部品（作りかけの buf に足していく。時刻と長さは秒） ---- */

static float *buf;
static int buf_len;

static float envelope(float t, float dur, float attack, float tau)
{
    float e = t < attack ? t / attack : expf(-(t - attack) / tau);
    float left = dur - t;
    return left < 0.005f ? e * left / 0.005f : e;
}

/* 高さが f0 から f1 へ動く音。h2 と h3 は 2 倍音と 3 倍音の強さ */
static void tone(float at, float dur, float f0, float f1, float attack, float tau, float amp, float h2, float h3)
{
    int s = (int)(at * SND_RATE), n = (int)(dur * SND_RATE);
    float ph = 0.0f, f = f0, k = powf(f1 / f0, 1.0f / (float)n);
    for (int i = 0; i < n && s + i < buf_len; i++) {
        float e = envelope((float)i / SND_RATE, dur, attack, tau);
        buf[s + i] += amp * e * (sinf(ph) + h2 * sinf(2.0f * ph) + h3 * sinf(3.0f * ph));
        ph += PI2 * f / SND_RATE;
        if (ph > PI2)
            ph -= PI2;
        f *= k;
    }
}

/* 帯域を f0 から f1 へ動かす雑音。q は帯域の広さ（小さいほど狭い） */
static void hiss(float at, float dur, float f0, float f1, float q, float attack, float tau, float amp)
{
    int s = (int)(at * SND_RATE), n = (int)(dur * SND_RATE);
    float low = 0.0f, band = 0.0f, f = f0, k = powf(f1 / f0, 1.0f / (float)n);
    for (int i = 0; i < n && s + i < buf_len; i++) {
        float c = 2.0f * sinf(PI2 * 0.5f * f / SND_RATE);
        low += c * band;
        band += c * (noise() - low - q * band);
        buf[s + i] += amp * band * envelope((float)i / SND_RATE, dur, attack, tau);
        f *= k;
    }
}

/* 鐘のような、倍音のずれた音 */
static void bell(float at, float f, float tau, float amp)
{
    tone(at, tau * 5.0f, f, f, 0.003f, tau, amp, 0.0f, 0.0f);
    tone(at, tau * 2.5f, f * 2.76f, f * 2.76f, 0.002f, tau * 0.45f, amp * 0.35f, 0.0f, 0.0f);
    tone(at, tau * 1.5f, f * 5.40f, f * 5.40f, 0.001f, tau * 0.2f, amp * 0.15f, 0.0f, 0.0f);
}

/* 1 つの効果音を buf に作り、大きさ（いちばん大きいところ）を返す。
 * 本体のスピーカーは小さく低い音が出ないので、低い音にも 300 Hz より上の成分を入れておく */
static float build(snd_id_t id)
{
    switch (id) {
    case SND_STEP:
        hiss(0.0f, 0.07f, 900, 420, 0.7f, 0.002f, 0.014f, 1.0f);
        hiss(0.012f, 0.06f, 2600, 1900, 0.5f, 0.004f, 0.012f, 0.25f);
        return 0.20f;
    case SND_SPLASH:
        hiss(0.0f, 0.22f, 1100, 2600, 0.6f, 0.006f, 0.05f, 0.9f);
        tone(0.03f, 0.07f, 480, 980, 0.004f, 0.025f, 0.35f, 0, 0);
        tone(0.09f, 0.06f, 700, 1300, 0.004f, 0.02f, 0.25f, 0, 0);
        return 0.18f;
    case SND_SWING:
        hiss(0.0f, 0.20f, 700, 2600, 0.45f, 0.07f, 0.035f, 1.0f);
        return 0.22f;
    case SND_HIT:
        hiss(0.0f, 0.10f, 3200, 900, 0.8f, 0.001f, 0.018f, 1.0f);
        tone(0.0f, 0.16f, 420, 130, 0.001f, 0.045f, 1.0f, 0.5f, 0.25f);
        tone(0.004f, 0.18f, 2350, 2350, 0.001f, 0.035f, 0.18f, 0, 0);
        tone(0.004f, 0.16f, 3710, 3710, 0.001f, 0.025f, 0.12f, 0, 0);
        return 0.50f;
    case SND_KILL:
        tone(0.0f, 0.42f, 520, 90, 0.002f, 0.13f, 1.0f, 0.55f, 0.35f);
        hiss(0.0f, 0.16f, 2200, 500, 0.8f, 0.001f, 0.04f, 0.9f);
        for (int i = 0; i < 9; i++)     /* 崩れる */
            hiss(0.12f + 0.035f * (float)i + 0.02f * unit(), 0.05f, 900 + 900 * unit(), 500, 0.4f, 0.001f, 0.010f,
                 0.55f - 0.05f * (float)i);
        return 0.50f;
    case SND_HURT:
        tone(0.0f, 0.24f, 330, 150, 0.001f, 0.075f, 1.0f, 0.7f, 0.5f);
        tone(0.0f, 0.24f, 349, 141, 0.001f, 0.075f, 0.7f, 0.6f, 0.4f);
        hiss(0.0f, 0.09f, 1500, 500, 0.9f, 0.001f, 0.025f, 1.0f);
        return 0.55f;
    case SND_GOLD:
        bell(0.0f, 2093, 0.05f, 0.6f);
        bell(0.055f, 2637, 0.06f, 0.8f);
        bell(0.12f, 3136, 0.10f, 0.7f);
        return 0.26f;
    case SND_ITEM:
        tone(0.0f, 0.12f, 659, 659, 0.004f, 0.04f, 0.8f, 0.3f, 0.1f);
        tone(0.07f, 0.22f, 988, 988, 0.004f, 0.06f, 0.9f, 0.3f, 0.1f);
        return 0.26f;
    case SND_HEAL: {
        static const float f[] = { 523, 659, 784, 1047, 1319 };
        for (int i = 0; i < 5; i++)
            tone(0.075f * (float)i, 0.65f, f[i], f[i], 0.02f, 0.16f, 0.6f, 0.2f, 0.05f);
        return 0.32f;
    }
    case SND_GLOW:                      /* 力がつく、武器や鎧が光る */
        tone(0.0f, 0.8f, 440, 880, 0.18f, 0.18f, 0.6f, 0.4f, 0.2f);
        tone(0.0f, 0.8f, 443, 887, 0.18f, 0.18f, 0.6f, 0.4f, 0.2f);
        bell(0.30f, 1760, 0.12f, 0.35f);
        return 0.32f;
    case SND_LEVEL: {
        static const float f[] = { 523, 659, 784, 1047 };
        for (int i = 0; i < 4; i++)
            tone(0.09f * (float)i, i == 3 ? 0.8f : 0.16f, f[i], f[i], 0.004f, i == 3 ? 0.25f : 0.08f, 0.7f, 0.5f, 0.3f);
        tone(0.27f, 0.8f, 784, 784, 0.004f, 0.22f, 0.4f, 0.4f, 0.2f);
        bell(0.27f, 2093, 0.18f, 0.25f);
        return 0.40f;
    }
    case SND_TELEPORT:
        for (int i = 0; i < 10; i++) {
            float f = 500.0f * powf(1.19f, (float)i);
            tone(0.045f * (float)i, 0.25f, f, f * 1.5f, 0.02f, 0.06f, 0.5f, 0.2f, 0);
        }
        hiss(0.0f, 0.7f, 600, 5000, 0.3f, 0.35f, 0.10f, 0.6f);
        return 0.35f;
    case SND_FOUND:                     /* 石の戸がずれて、高い音で知らせる */
        for (int i = 0; i < 14; i++)
            hiss(0.028f * (float)i, 0.06f, 520 + 260 * unit(), 420, 0.5f, 0.004f, 0.02f, 0.8f);
        bell(0.42f, 1175, 0.12f, 0.45f);
        bell(0.54f, 1568, 0.18f, 0.5f);
        return 0.38f;
    case SND_DIE: {
        static const float f[] = { 440, 415, 349, 294 };
        for (int i = 0; i < 4; i++) {
            float d = i == 3 ? 1.4f : 0.4f;
            tone(0.26f * (float)i, d, f[i], f[i] * 0.985f, 0.01f, d * 0.28f, 0.7f, 0.5f, 0.3f);
        }
        tone(0.78f, 1.5f, 147, 143, 0.01f, 0.4f, 0.8f, 0.7f, 0.5f);
        return 0.45f;
    }
    case SND_WIN: {
        static const float f[] = { 523, 523, 659, 784, 659, 784, 1047 };
        static const float at[] = { 0.0f, 0.13f, 0.26f, 0.39f, 0.60f, 0.73f, 0.88f };
        for (int i = 0; i < 7; i++) {
            float d = i == 6 ? 1.5f : 0.24f;
            tone(at[i], d, f[i], f[i], 0.005f, d * 0.35f, 0.7f, 0.5f, 0.3f);
            tone(at[i], d, f[i] * 0.749f, f[i] * 0.749f, 0.005f, d * 0.3f, 0.35f, 0.4f, 0.2f);
        }
        bell(0.88f, 2093, 0.28f, 0.3f);
        bell(1.02f, 2637, 0.28f, 0.2f);
        return 0.45f;
    }
    case SND_STEAL:                     /* 大鴉の声 2 つ */
        for (int i = 0; i < 2; i++) {
            float at = 0.24f * (float)i;
            tone(at, 0.19f, 760, 560, 0.015f, 0.09f, 0.6f, 0.8f, 0.7f);
            tone(at, 0.19f, 817, 590, 0.015f, 0.09f, 0.5f, 0.8f, 0.7f);
            hiss(at, 0.19f, 1900, 1400, 0.5f, 0.015f, 0.08f, 0.9f);
        }
        return 0.36f;
    case SND_DRINK:
        for (int i = 0; i < 3; i++) {
            float at = 0.13f * (float)i;
            tone(at, 0.09f, 330 + 40 * (float)i, 640 + 60 * (float)i, 0.012f, 0.03f, 0.9f, 0.25f, 0);
            hiss(at, 0.05f, 900, 1500, 0.4f, 0.005f, 0.012f, 0.3f);
        }
        return 0.30f;
    case SND_READ:                      /* 巻物を広げる */
        for (int i = 0; i < 16; i++)
            hiss(0.022f * (float)i + 0.012f * unit(), 0.05f, 2600 + 2600 * unit(), 2400, 0.6f, 0.004f, 0.012f,
                 0.4f + 0.5f * unit());
        return 0.28f;
    case SND_EAT:
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 5; k++)
                hiss(0.17f * (float)i + 0.013f * (float)k, 0.04f, 1500 + 1300 * unit(), 900, 0.5f, 0.001f, 0.008f,
                     0.5f + 0.5f * unit());
        return 0.34f;
    case SND_EQUIP:
        hiss(0.0f, 0.12f, 1800, 4200, 0.4f, 0.05f, 0.03f, 0.6f);
        bell(0.09f, 1480, 0.07f, 0.6f);
        bell(0.10f, 1973, 0.05f, 0.4f);
        return 0.28f;
    case SND_DROP:
        tone(0.0f, 0.12f, 380, 170, 0.001f, 0.03f, 0.9f, 0.4f, 0.2f);
        hiss(0.0f, 0.08f, 1200, 500, 0.7f, 0.001f, 0.018f, 0.7f);
        return 0.28f;
    case SND_DRIP:
        tone(0.0f, 0.10f, 1150, 1750, 0.002f, 0.022f, 1.0f, 0, 0);
        return 0.10f;
    case SND_COUNT:
        break;
    }
    return 0.0f;
}

void snd_prepare(void)
{
    if (ready)
        return;
    buf = malloc(MAX_FRAMES * sizeof *buf);
    if (!buf)
        return;
    buf_len = MAX_FRAMES;
    for (int id = 0; id < SND_COUNT; id++) {
        memset(buf, 0, MAX_FRAMES * sizeof *buf);
        float peak_to = build((snd_id_t)id), peak = 0.0f;
        for (int i = 0; i < MAX_FRAMES; i++)
            peak = fmaxf(peak, fabsf(buf[i]));
        int len = MAX_FRAMES;
        while (len > 1 && fabsf(buf[len - 1]) < peak * 0.0005f)
            len--;
        int16_t *w = malloc((size_t)len * sizeof *w);
        if (!w || peak <= 0.0f) {
            free(w);
            continue;
        }
        for (int i = 0; i < len; i++) {
            float out = len - i < 96 ? (float)(len - 1 - i) / 96.0f : 1.0f;    /* 終わりをなめらかに */
            w[i] = (int16_t)(buf[i] / peak * peak_to * out * 32767.0f);
        }
        bank[id].wave = w;
        bank[id].len = len;
    }
    free(buf);
    buf = NULL;
    ready = true;
}

const int16_t *snd_wave(snd_id_t id, int *frames)
{
    *frames = bank[id].len;
    return bank[id].wave;
}

/* ---- 重ねて鳴らす ---- */

/* audio_lock の中で呼ぶ */
static void start(snd_id_t id, float pitch, float pan, float gain, int delay)
{
    if (!bank[id].wave)
        return;
    voice_t *v = NULL;
    float most = -1.0f;
    for (int i = 0; i < VOICES; i++) {
        if (!voice[i].wave) {
            v = &voice[i];
            break;
        }
        /* 空きがなければ、いちばん終わりに近いものを止めて使う */
        float done = voice[i].pos / (float)voice[i].len;
        if (done > most) {
            most = done;
            v = &voice[i];
        }
    }
    pan = pan < -1.0f ? -1.0f : pan > 1.0f ? 1.0f : pan;
    *v = (voice_t){ .wave = bank[id].wave, .len = bank[id].len, .step = pitch, .delay = delay,
                    .gl = gain * (pan > 0 ? 1.0f - 0.7f * pan : 1.0f), .gr = gain * (pan < 0 ? 1.0f + 0.7f * pan : 1.0f) };
}

void snd_play(snd_id_t id, float pitch, float pan, float gain, int delay_ms)
{
    if (!ready)
        return;
    audio_lock();
    start(id, pitch, pan, gain, delay_ms * (SND_RATE / 1000));
    audio_unlock();
}

void snd_ambience(float w, float f, float l)
{
    if (!ready)
        return;
    audio_lock();
    wind_to = w;
    fire_to = f;
    lava_to = l;
    audio_unlock();
}

void snd_set_on(bool on)
{
    audio_lock();
    master_to = on ? 1.0f : 0.0f;
    audio_unlock();
}

/* 帯域を通す（状態変数フィルター） */
typedef struct { float low, band; } svf_t;

static float bandpass(svf_t *s, float in, float c, float q)
{
    s->low += c * s->band;
    s->band += c * (in - s->low - q * s->band);
    return s->band;
}

/* 洞窟の音を 1 サンプル */
static float ambience(void)
{
    static svf_t gust, crackle;
    static float lfo1, lfo2, spark, blip_amp, blip_ph, blip_f = 200.0f;
    static float wind_c = 0.05f, wind_g;
    static int tick, drip_in = SND_RATE * 2;

    if (--tick <= 0) {                  /* ゆっくり変わるものは 64 サンプルごと */
        tick = 64;
        const float dt = 64.0f / SND_RATE;
        lfo1 = fmodf(lfo1 + dt * PI2 * 0.071f, PI2);
        lfo2 = fmodf(lfo2 + dt * PI2 * 0.113f, PI2);
        float sway = sinf(lfo1) * 0.5f + sinf(lfo2) * 0.5f;
        wind_c = PI2 * (420.0f + 160.0f * sway) / SND_RATE;
        wind += (wind_to - wind) * 0.004f;
        fire += (fire_to - fire) * 0.008f;
        lava += (lava_to - lava) * 0.008f;
        wind_g = wind * (0.65f + 0.35f * sway) * 0.05f;
    }
    if (--drip_in <= 0) {
        drip_in = (int)(SND_RATE * (2.5f + 7.0f * unit()));
        start(SND_DRIP, 0.8f + 0.5f * unit(), noise() * 0.9f, wind * (0.4f + 0.6f * unit()), 0);
    }

    float n = noise();
    float out = bandpass(&gust, n, wind_c, 0.5f) * wind_g;
    if (fire > 0.001f) {                /* はぜる音：ときどきの短い雑音 */
        if (unit() < 14.0f / SND_RATE)
            spark = 0.3f + 0.7f * unit();
        spark *= 0.9965f;
        out += bandpass(&crackle, n * (spark + 0.03f), 0.34f, 0.7f) * fire * 0.10f;
    }
    if (lava > 0.001f) {                /* 泡：高さの上がる短い音 */
        if (blip_amp < 0.01f && unit() < 5.0f / SND_RATE) {
            blip_amp = 0.4f + 0.6f * unit();
            blip_f = 170.0f + 190.0f * unit();
        }
        blip_ph += PI2 * blip_f / SND_RATE;
        if (blip_ph > PI2)
            blip_ph -= PI2;
        blip_f *= 1.00007f;
        blip_amp *= 0.9995f;
        out += (sinf(blip_ph) + 0.3f * sinf(2.0f * blip_ph)) * blip_amp * lava * 0.07f;
    }
    return out;
}

/* 0.7 までそのまま、その上はなだらかに 1 へ近づける */
static float soft(float x)
{
    float a = fabsf(x);
    if (a <= 0.7f)
        return x;
    a = 0.7f + 0.3f * (1.0f - expf(-(a - 0.7f) / 0.3f));
    return x < 0 ? -a : a;
}

void snd_render(int16_t *out, int frames)
{
    for (int i = 0; i < frames; i++) {
        float amb = ambience(), l = 0.0f, r = 0.0f;
        for (int k = 0; k < VOICES; k++) {
            voice_t *v = &voice[k];
            if (!v->wave)
                continue;
            if (v->delay > 0) {
                v->delay--;
                continue;
            }
            int p = (int)v->pos;
            if (p + 1 >= v->len) {
                v->wave = NULL;
                continue;
            }
            float f = v->pos - (float)p;
            float s = ((float)v->wave[p] * (1.0f - f) + (float)v->wave[p + 1] * f) * (1.0f / 32768.0f);
            l += s * v->gl;
            r += s * v->gr;
            v->pos += v->step;
        }
        /* こだま：高い音ほど早く消える */
        float in = (l + r) * 0.5f;
        float el = echo_l[echo_li], er = echo_r[echo_ri];
        damp_l += (el - damp_l) * 0.35f;
        damp_r += (er - damp_r) * 0.35f;
        echo_l[echo_li] = in + damp_r * 0.42f + 1e-18f;
        echo_r[echo_ri] = in + damp_l * 0.42f + 1e-18f;
        echo_li = echo_li + 1 == ECHO_L ? 0 : echo_li + 1;
        echo_ri = echo_ri + 1 == ECHO_R ? 0 : echo_ri + 1;

        master += (master_to - master) * 0.0005f;
        out[i * 2] = (int16_t)(soft((l + amb + damp_l * 0.30f) * master) * 32767.0f);
        out[i * 2 + 1] = (int16_t)(soft((r + amb + damp_r * 0.30f) * master) * 32767.0f);
    }
}

bool snd_open(const char *device)
{
    snd_prepare();
    master = 0.0f;                      /* 鳴り始めをなめらかに */
    opened = ready && audio_open(snd_render, device);
    return opened;
}

void snd_close(void)
{
    if (opened)
        audio_close();
    opened = false;
}
