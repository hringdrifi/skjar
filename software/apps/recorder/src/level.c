#include "level.h"

#include <math.h>
#include <string.h>

/* 直流を取る 1 次のフィルタ y = x − x1 + R·y1。48 kHz で R = 0.999 なら、およそ 8 Hz より下を弱める */
#define DC_R 0.999f

static const int gains[LEVEL_GAIN_STEPS] = { 0, 12, 24, 36 };

void level_init(level_t *l, int gain_db)
{
    memset(l, 0, sizeof *l);
    level_set_gain(l, gain_db);
}

void level_set_gain(level_t *l, int gain_db)
{
    int best = gains[0];
    for (int i = 1; i < LEVEL_GAIN_STEPS; i++) {
        int d = gains[i] - gain_db, bd = best - gain_db;
        if ((d < 0 ? -d : d) < (bd < 0 ? -bd : bd))
            best = gains[i];
    }
    l->gain_db = best;
    l->gain = (float)pow(10.0, best / 20.0);
}

int level_next_gain(int gain_db)
{
    for (int i = 0; i < LEVEL_GAIN_STEPS; i++)
        if (gains[i] == gain_db)
            return gains[(i + 1) % LEVEL_GAIN_STEPS];
    return LEVEL_GAIN_DEFAULT;
}

int level_process(level_t *l, int16_t *samples, int count)
{
    int peak = 0;
    for (int i = 0; i < count; i++) {
        float x = samples[i];
        float y = x - l->x1 + DC_R * l->y1;
        l->x1 = x;
        l->y1 = y;
        float v = y * l->gain;
        if (v > 32767.0f)
            v = 32767.0f;
        else if (v < -32767.0f)
            v = -32767.0f;
        int s = (int)lrintf(v);
        samples[i] = (int16_t)s;
        if (s < 0)
            s = -s;
        if (s > peak)
            peak = s;
    }
    return peak;
}

double level_dbfs(int peak)
{
    if (peak <= 0)
        return -120.0;
    return 20.0 * log10(peak / 32767.0);
}
