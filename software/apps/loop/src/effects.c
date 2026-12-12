#include "engine.h"

#include <math.h>
#include <stdlib.h>

#define MAX_ECHO (ENGINE_RATE * 30 / ENGINE_TEMPO_MIN)
#define COMBS 4
#define COMB_MAX 1800

typedef struct {
    float echo[MAX_ECHO];
    int head;
    float comb[COMBS][COMB_MAX], damp[COMBS];
    int index[COMBS];
    float diffuse[557];
    int pos;
} returns_t;

struct fx_rack {
    returns_t sends[2], live[2];
    float low[2], high[2], wet[FX_PAN];
};

fx_rack_t *fx_create(void)
{
    return calloc(1, sizeof(fx_rack_t));
}

/* Logarithmic sweep. Zero always means bypass. */
int fx_frequency(int param, int amount)
{
    if (!amount)
        return 0;
    float position = (param == FX_LOW ? 100 - amount : amount) / 100.0f;
    return (int)lrintf(40.0f * powf(400.0f, position));
}

void fx_set(channel_fx_t *fx, int param, int value)
{
    if (param < 0 || param >= FX_COUNT)
        return;
    int min = param == FX_PAN ? -100 : 0;
    value = value < min ? min : value > 100 ? 100 : value;
    fx->value[param] = value;
    if (param == FX_LOW || param == FX_HIGH) {
        float a = 1.0f - expf(-6.2831853f * fx_frequency(param, value) / ENGINE_RATE);
        if (param == FX_LOW) {
            fx->low_coef = a;
            if (!value)
                fx->low = 0;
        } else {
            fx->high_coef = a;
            if (!value)
                fx->high = 0;
        }
    }
}

static float filter(float x, float *state, float coefficient)
{
    *state += coefficient * (x - *state);
    if (fabsf(*state) < 1e-15f)
        *state = 0;
    return *state;
}

static float drive(float x, float amount)
{
    float gain = 1.0f + amount * 14.0f;
    float sat = x * gain / (1.0f + fabsf(x) * gain);
    return x + amount * (sat - x);
}

void fx_channel(channel_fx_t *fx, float x, mix_frame_t *mix)
{
    const int *v = fx->value;
    if (v[FX_HIGH])
        x -= filter(x, &fx->high, fx->high_coef);
    if (v[FX_LOW])
        x = filter(x, &fx->low, fx->low_coef);
    if (v[FX_DRIVE])
        x = drive(x, v[FX_DRIVE] * 0.01f);
    /* Center keeps the original dual-mono level. */
    float pan = v[FX_PAN] * 0.01f;
    for (int c = 0; c < 2; c++) {
        float y = x * (1.0f + (c ? fminf(pan, 0) : -fmaxf(pan, 0)));
        mix->dry[c] += y;
        mix->delay[c] += y * (v[FX_DELAY] * 0.01f);
        mix->room[c] += y * (v[FX_ROOM] * 0.01f);
    }
}

static float echo(returns_t *r, float x, int delay)
{
    int read = r->head - delay;
    if (read < 0)
        read += MAX_ECHO;
    float y = r->echo[read];
    float next = x + 0.42f * y;
    r->echo[r->head] = fabsf(next) < 1e-12f ? 0 : next;
    if (++r->head == MAX_ECHO)
        r->head = 0;
    return y;
}

/* Four damped feedback combs followed by an all-pass diffuser.
 * Slightly different lengths keep the two channels decorrelated. */
static float room(returns_t *r, float x, int channel)
{
    static const int lengths[COMBS] = {1223, 1373, 1559, 1747};
    float sum = 0;
    for (int i = 0; i < COMBS; i++) {
        int pos = r->index[i];
        float y = r->comb[i][pos];
        float d = filter(y, &r->damp[i], 0.65f);
        r->comb[i][pos] = x + 0.78f * d;
        sum += y;
        r->index[i] = pos + 1 == lengths[i] + 29 * channel ? 0 : pos + 1;
    }
    float input = sum * 0.25f;
    float out = r->diffuse[r->pos] - 0.5f * input;
    float next = input + 0.5f * out;
    r->diffuse[r->pos] = fabsf(next) < 1e-12f ? 0 : next;
    if (++r->pos == 521 + 36 * channel)
        r->pos = 0;
    return out;
}

void fx_returns(fx_rack_t *rack, mix_frame_t *mix, int delay, unsigned held)
{
    /* A 5 ms crossfade avoids clicks. Live effects have separate history so
     * releasing a pad never cuts off a programmed track send. */
    float *wet = rack->wet;
    for (int i = 0; i < FX_PAN; i++) {
        float delta = 1.0f / (ENGINE_RATE * 0.005f);
        wet[i] = held & (1u << i) ? fminf(1, wet[i] + delta) : fmaxf(0, wet[i] - delta);
    }
    for (int c = 0; c < 2; c++) {
        float x = mix->dry[c];
        x += echo(&rack->sends[c], mix->delay[c], delay) * 0.65f;
        x += room(&rack->sends[c], mix->room[c], c) * 0.7f;
        float lo = filter(x, &rack->low[c], 0.055f);
        x += wet[FX_LOW] * (lo - x);
        x -= wet[FX_HIGH] * filter(x, &rack->high[c], 0.105f);
        x = drive(x, wet[FX_DRIVE]);
        float delayed = echo(&rack->live[c], x, delay);
        float reverb = room(&rack->live[c], x, c);
        mix->dry[c] = x + wet[FX_DELAY] * 0.72f * delayed + wet[FX_ROOM] * 0.9f * reverb;
    }
}
