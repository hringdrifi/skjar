/*
 * skjar-loop の音のエンジン（engine.h）。
 *
 * ドラムはサンプルを使わず、その場で作る（808 ふう）。パラメーターが 50 のときの音（括弧の中は動かせる範囲）：
 *   KICK ：正弦波。高さを 155 Hz から 45 Hz（TUNE で 22.5〜90 Hz）へすばやく下げ、τ 0.28 秒（DECAY で 0.07〜1.1 秒）で
 *          消える。頭に短い雑音（アタック）。PUNCH は、下げ始める高さの上乗せ（0〜220 Hz）とアタックの大きさ
 *   SNARE：185 Hz と 330 Hz の胴の音（τ 60 ms。TUNE で ±1 オクターブ）と、高域通過した雑音
 *          （τ 150 ms。DECAY で 47〜470 ms。SNAPPY で大きさ 0〜2 倍）
 *   CLAP ：1.2 kHz（TONE で 0.5〜2.8 kHz）の帯域通過の雑音。10 ms（SPREAD で 5〜20 ms）おきに 3 回たたき、
 *          あとに τ 150 ms（DECAY で 47〜470 ms）の残り
 *   HAT  ：7 kHz（TONE で 3.5〜14 kHz）の高域通過（2 段）の雑音。τ 40 ms（DECAY で 7〜230 ms。開いたハットまで）
 * サンプラーは、PITCH で読む速さを変え（線形補間）、START で頭を削り、DECAY で途中から絞り、REVERSE で逆から読む。
 * リミッターは、ピークを即座に追い、80 ms で戻る。追った値でゲインを決めるので、出す音は ENGINE_LIMIT を超えない。
 */
#include "engine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TWO_PI      6.28318530717958647692f
#define MASTER_GAIN 0.8f
#define LIM_RELEASE_S 0.08f

const int engine_sound_order[SOUND_COUNT] = {
    DRUM_KICK, DRUM_SNARE, DRUM_CLAP, DRUM_HAT, BASS, LEAD, SAMPLER, MIDI_OUT,
};

static const char *const names[SOUND_COUNT] = {
    "KICK", "SNARE", "CLAP", "HAT", "SAMPLE", "BASS", "LEAD", "MIDI OUT",
};

/* ドラムごとの大きさ */
static const float drum_level[ENGINE_DRUMS] = { 0.95f, 0.55f, 0.6f, 0.3f };

static const param_def_t defs[SOUND_COUNT][ENGINE_PARAMS] = {
    { { "TUNE", 0, 100, 50, 5 }, { "DECAY", 0, 100, 50, 5 }, { "PUNCH", 0, 100, 50, 5 } },
    { { "TUNE", 0, 100, 50, 5 }, { "DECAY", 0, 100, 50, 5 }, { "SNAPPY", 0, 100, 50, 5 } },
    { { "TONE", 0, 100, 50, 5 }, { "DECAY", 0, 100, 50, 5 }, { "SPREAD", 0, 100, 50, 5 } },
    { { "TONE", 0, 100, 50, 5 }, { "DECAY", 0, 100, 50, 5 } },
    { { "PITCH", -12, 12, 0, 1 }, { "START", 0, 90, 0, 5 }, { "DECAY", 0, 100, 100, 5 }, { "REVERSE", 0, 1, 0, 1 } },
    { { "OCT", -3, 2, -2, 1 }, { "DECAY", 0, 100, 45, 5 }, { "TONE", 0, 100, 35, 5 } },
    { { "OCT", -3, 2, 0, 1 }, { "DECAY", 0, 100, 60, 5 }, { "TONE", 0, 100, 60, 5 } },
    { { "CHAN", 1, 16, 1, 1 }, { "GATE", 5, 100, 75, 5 } },
};

const param_def_t *engine_param_def(int track, int k)
{
    if (track < 0 || track >= ENGINE_TRACKS || k < 0 || k >= ENGINE_PARAMS)
        return NULL;
    const param_def_t *d = &defs[track][k];
    return d->name ? d : NULL;
}

int engine_param_count(int track)
{
    int n = 0;
    while (n < ENGINE_PARAMS && engine_param_def(track, n))
        n++;
    return n;
}

void engine_set_param(engine_t *e, int track, int k, int value)
{
    if (track < 0 || track >= ENGINE_TRACKS)
        return;
    const param_def_t *d = engine_param_def(e->tracks[track].sound, k);
    if (!d)
        return;
    if (value < d->min)
        value = d->min;
    if (value > d->max)
        value = d->max;
    e->tracks[track].param[k] = value;
}

void engine_param_text(int track, int k, int value, char *out, int size)
{
    const param_def_t *d = engine_param_def(track, k);
    if (!d) {
        snprintf(out, (size_t)size, "-");
        return;
    }
    if (strcmp(d->name, "PITCH") == 0)
        snprintf(out, (size_t)size, "%+d st", value);
    else if (strcmp(d->name, "START") == 0)
        snprintf(out, (size_t)size, "%d %%", value);
    else if (strcmp(d->name, "REVERSE") == 0)
        snprintf(out, (size_t)size, "%s", value ? "ON" : "OFF");
    else if (track == SAMPLER && strcmp(d->name, "DECAY") == 0 && value >= d->max)
        snprintf(out, (size_t)size, "OFF");
    else
        snprintf(out, (size_t)size, "%d", value);
}

/* 50 を真ん中にして、50 ずつで 2^oct 倍になる */
static float scale(int v, float oct_per_50)
{
    return exp2f((v - 50) / 50.0f * oct_per_50);
}

bool engine_region(const track_t *t, int slice, int *start, int *end)
{
    int frames = t->sample.frames;
    if (!t->sample.data || frames <= 0 || slice < 0 || slice > ENGINE_TRACKS)
        return false;
    int last = t->trim_out > 0 && t->trim_out <= frames ? t->trim_out : frames;
    int first = t->trim_in >= 0 && t->trim_in < last ? t->trim_in : 0;
    int span = last - first;
    if (slice && span < ENGINE_TRACKS)
        return false;
    *start = slice ? first + span * (slice - 1) / ENGINE_TRACKS : first;
    *end = slice ? first + span * slice / ENGINE_TRACKS : last;
    return true;
}

/* 鳴らし始めるときに、パラメーターから声の値を決める */
static void prepare_voice(track_t *t, int which, int note, const int *p, int start, int end)
{
    voice_t *v = &t->v;
    memset(v, 0, sizeof *v);
    switch (which) {
    case DRUM_KICK:
        v->f0 = 45.0f * scale(p[0], 1.0f);
        v->sweep = 110.0f * p[2] / 50.0f;
        v->sweep_tau = 0.035f;
        v->noise_amt = 0.25f * p[2] / 50.0f;
        v->tau = 0.28f * scale(p[1], 2.0f);
        v->length = v->tau * 6.0f + 0.05f;
        break;
    case DRUM_SNARE:
        v->f0 = 185.0f * scale(p[0], 1.0f);
        v->tau = 0.06f;
        v->tau2 = 0.15f * scale(p[1], 5.0f / 3.0f);
        v->noise_amt = 0.9f * p[2] / 50.0f;
        v->length = (v->tau2 > v->tau ? v->tau2 : v->tau) * 6.0f;
        break;
    case DRUM_CLAP: {
        float fc = 1200.0f * scale(p[0], 1.25f);
        v->coef = 2.0f * sinf(3.14159265f * fc / ENGINE_RATE);
        v->tau2 = 0.15f * scale(p[1], 5.0f / 3.0f);
        v->spread = 0.010f * scale(p[2], 1.0f);
        v->length = 3.0f * v->spread + v->tau2 * 6.0f;
        break;
    }
    case DRUM_HAT: {
        float fc = 7000.0f * scale(p[0], 1.0f);
        v->coef = 1.0f - expf(-TWO_PI * fc / ENGINE_RATE);
        v->tau = 0.04f * scale(p[1], 2.5f);
        v->length = v->tau * 7.0f;
        break;
    }
    case BASS:
    case LEAD:
        v->f0 = 440.0f * exp2f((note - 69) / 12.0f + p[0]);
        v->tau = 0.15f * scale(p[1], 2.0f);
        v->coef = p[2] / 100.0f;
        v->length = 6.0f * v->tau;
        break;
    case SAMPLER: {
        double last = end - 1;
        double first = fmin(last, start + (end - start) * p[1] / 100.0);
        v->rate = exp2((p[0] + note - 60) / 12.0);
        if (p[3]) {
            v->from = last;
            v->to = first;
        } else {
            v->from = first;
            v->to = last;
        }
        v->tau = p[2] >= 100 ? 0.0f : 0.03f * exp2f(p[2] / 14.0f);
        break;
    }
    }
}

const char *engine_track_name(int track)
{
    return (track >= 0 && track < ENGINE_TRACKS) ? names[track] : "?";
}

static const int intervals[][2] = {{0,0}, {4,7}, {3,7}, {3,6}};

static bool silent(const engine_t *e, int track)
{
    unsigned bit = 1u << track;
    return e->tracks[track].mute || (e->temporary & bit) || (e->solo && !(e->solo & bit));
}

void engine_note_off(engine_t *e, int track)
{
    track_t *t = &e->tracks[track];
    if (t->gate_left && e->midi) {
        e->midi(0x80 | t->midi_channel, t->midi_note, 0);
        for (int j = 0; t->chord && j < 2; j++)
            e->midi(0x80 | t->midi_channel, t->midi_note + intervals[t->chord][j], 0);
    }
    t->gate_left = 0;
}

void engine_set_sound(engine_t *e, int track, int sound)
{
    if (track < 0 || track >= ENGINE_TRACKS || sound < 0 || sound >= SOUND_COUNT)
        return;
    track_t *t = &e->tracks[track];
    t->remaining = 0;
    engine_note_off(e, track);
    t->active = false;
    t->fx.low = t->fx.high = 0;
    t->sound = sound;
    for (int k = 0; k < ENGINE_PARAMS; k++)
        t->param[k] = defs[sound][k].def;
    if (sound == MIDI_OUT)
        t->param[0] = track + 1;
}

void engine_init(engine_t *e)
{
    memset(e, 0, sizeof *e);
    e->chance_seed = 1;
    for (int p = 0; p < ENGINE_PATTERNS; p++) {
        e->patterns[p].length = ENGINE_BAR;
        for (int t = 0; t < ENGINE_TRACKS; t++)
            for (int i = 0; i < ENGINE_STEPS; i++)
                e->patterns[p].cells[t][i] = STEP_DEFAULT;
    }
    e->octave = 4;
    e->tempo = 120;
    e->swing = ENGINE_SWING_MIN;
    e->step = -1;
    e->noise_seed = 0x12345678u;
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        e->tracks[t].volume = 80;
        engine_set_sound(e, t, engine_sound_order[t]);
    }
}

void engine_default_pattern(engine_t *e)
{
    pattern_t *p = &e->patterns[e->selected];
    for (int t = 0; t < ENGINE_TRACKS; t++)
        for (int i = 0; i < ENGINE_STEPS; i++)
            p->cells[t][i] = STEP_DEFAULT;
    for (int s = 0; s < ENGINE_BAR; s++) {
        p->cells[DRUM_KICK][s].on = (s % 4) == 0;
        p->cells[DRUM_HAT][s].on = (s % 4) == 2;
    }
    p->cells[DRUM_SNARE][4].on = true;
    p->cells[DRUM_SNARE][12].on = true;
    p->cells[DRUM_CLAP][14].on = true;
    e->tempo = 112;
    e->swing = 54;
}

void engine_free(engine_t *e)
{
    free(e->rack);
    e->rack = NULL;
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        free(e->tracks[t].sample.data);
        e->tracks[t].sample.data = NULL;
        e->tracks[t].sample.frames = 0;
    }
}

void engine_select(engine_t *e, int pattern)
{
    if (pattern < 0 || pattern >= ENGINE_PATTERNS)
        return;
    e->selected = pattern;
    if (!e->playing)
        e->current = pattern;
}

void engine_play(engine_t *e)
{
    e->current = e->selected;
    e->chain_pos = 0;
    if (e->mode && e->chain_len)
        e->current = e->chain[0];
    e->pulse_at = 0;
    e->pulses = 0;
    if (e->sync == 1 && e->midi)
        e->midi(0xfa, 0, 0);
    e->playing = true;
    e->clock = 0.0;
    e->next_index = 0;
    e->pattern_tick = 0;
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        e->tracks[t].early = e->tracks[t].played_live = false;
        e->tracks[t].early_at = -1;
        e->tracks[t].remaining = 0;
    }
    e->next_step_at = 0.0;
    e->step = -1;
}

void engine_stop(engine_t *e)
{
    for (int i = 0; i < ENGINE_TRACKS; i++)
        engine_note_off(e, i);
    e->current = e->selected;
    if (e->playing && e->sync == 1 && e->midi)
        e->midi(0xfc, 0, 0);
    e->playing = false;
    e->step = -1;
}

void engine_trigger(engine_t *e, int track)
{
    engine_note(e, track, 60);
}

static void hit(engine_t *e, int track, step_t step, double interval)
{
    track_t *t = &e->tracks[track];
    int params[ENGINE_PARAMS];
    memcpy(params, t->param, sizeof params);
    if (step.lock_mask && step.lock_sound == t->sound) {
        for (int k = 0; k < ENGINE_PARAMS; k++) {
            const param_def_t *d = engine_param_def(t->sound, k);
            if (d && (step.lock_mask & (1 << k))) {
                int value = step.locks[k];
                params[k] = value < d->min ? d->min : value > d->max ? d->max : value;
            }
        }
    }
    t->triggers++;
    int start = 0, end = 0;
    if (t->sound == SAMPLER && !engine_region(t, step.slice, &start, &end))
        return;
    if (t->choke && !silent(e, track) && t->volume && (t->sound != MIDI_OUT || e->midi)) {
        for (int i = 0; i < ENGINE_TRACKS; i++) {
            if (i != track && e->tracks[i].choke == t->choke) {
                e->tracks[i].active = false;
                engine_note_off(e, i);
            }
        }
    }
    int chord = !engine_is_drum(t->sound) && step.note <= 120 && step.chord <= 3 ? step.chord : 0;
    t->gain = step.velocity / 127.0f;
    if (t->sound == MIDI_OUT) {
        engine_note_off(e, track);
        if (e->midi && !silent(e, track) && t->volume) {
            t->chord = chord;
            t->midi_channel = params[0] - 1;
            t->midi_note = step.note;
            int gate = step.gate ? step.gate : params[1];
            t->gate_left = (int)(interval * gate / 100.0);
            int velocity = t->volume * step.velocity / 100;
            e->midi(0x90 | t->midi_channel, step.note, velocity ? velocity : 1);
            for (int j = 0; chord && j < 2; j++)
                e->midi(0x90 | t->midi_channel, step.note + intervals[chord][j], velocity ? velocity : 1);
        }
        return;
    }
    t->cut_left = (int)(interval * step.gate / 100.0);
    t->active = true;
    t->pos = 0;
    t->spos = 0.0;
    t->phase = 0.0f;
    t->chord = chord;
    prepare_voice(t, t->sound, step.note, params, start, end);
    for (int j = 0; chord && j < 2; j++) {
        track_t *v = &e->harmony[track][j];
        v->sound = t->sound;
        v->sample = t->sample;
        v->active = true;
        v->pos = 0;
        v->spos = 0;
        prepare_voice(v, t->sound, step.note + intervals[chord][j], params, start, end);
    }
}

void engine_preview(engine_t *e, int track, step_t step)
{
    if (track >= 0 && track < ENGINE_TRACKS)
        hit(e, track, step, engine_step_frames(e));
}

void engine_note(engine_t *e, int track, int note)
{
    if (note < 0 || note > 127)
        return;
    step_t step = STEP_DEFAULT;
    step.note = (uint8_t)note;
    engine_preview(e, track, step);
}

float *engine_set_sample(engine_t *e, int track, float *data, int frames)
{
    if (track < 0 || track >= ENGINE_TRACKS)
        return data;
    track_t *t = &e->tracks[track];
    float *old = t->sample.data;
    t->active = false;
    t->sample.data = data;
    t->sample.frames = data ? frames : 0;
    return old;
}

/* All allocations are completed before taking the audio lock. Each track owns
 * a separate buffer, so replacing a slice never invalidates the other voices. */
void engine_map_slices(engine_t *e, float *data[ENGINE_TRACKS], int frames, int start, int end,
                       float *old[ENGINE_TRACKS])
{
    for (int i = 0; i < ENGINE_TRACKS; i++) {
        engine_set_sound(e, i, SAMPLER);
        old[i] = engine_set_sample(e, i, data[i], frames);
        e->tracks[i].trim_in = start + (end - start) * i / ENGINE_TRACKS;
        e->tracks[i].trim_out = start + (end - start) * (i + 1) / ENGINE_TRACKS;
    }
}

void engine_start_capture(engine_t *e, float *buffer, int capacity)
{
    e->capture = buffer;
    e->capture_limit = capacity;
    e->captured = 0;
}

int engine_stop_capture(engine_t *e)
{
    e->capture = NULL;
    return e->captured;
}

void engine_set_tempo(engine_t *e, int bpm)
{
    if (bpm < ENGINE_TEMPO_MIN)
        bpm = ENGINE_TEMPO_MIN;
    if (bpm > ENGINE_TEMPO_MAX)
        bpm = ENGINE_TEMPO_MAX;
    e->tempo = bpm;
}

void engine_set_swing(engine_t *e, int swing)
{
    if (swing < ENGINE_SWING_MIN)
        swing = ENGINE_SWING_MIN;
    if (swing > ENGINE_SWING_MAX)
        swing = ENGINE_SWING_MAX;
    e->swing = swing;
}

double engine_step_frames(const engine_t *e)
{
    return 60.0 * ENGINE_RATE / (e->tempo * 4.0);
}

/* 裏の 16 分（奇数のステップ）を遅らせる量。swing は 2 つのステップの組の中で、裏が始まる位置（%） */
static double swing_delay(const engine_t *e, uint32_t index)
{
    if ((index & 1u) == 0)
        return 0.0;
    return (e->swing / 50.0 - 1.0) * engine_step_frames(e);
}

double engine_step_offset(const engine_t *e, int s)
{
    return s * engine_step_frames(e) + swing_delay(e, (uint32_t)s);
}

/* ---- 声 ---- */

static float noise(engine_t *e)
{
    uint32_t x = e->noise_seed;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    e->noise_seed = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

static float drum_voice(engine_t *e, int which, track_t *t)
{
    const voice_t *v = &t->v;
    float s = (float)t->pos / ENGINE_RATE;
    float out = 0.0f;
    switch (which) {
    case DRUM_KICK: {
        float f = v->f0 + v->sweep * expf(-s / v->sweep_tau);
        t->phase += f / ENGINE_RATE;
        if (t->phase >= 1.0f)
            t->phase -= 1.0f;
        out = sinf(TWO_PI * t->phase) * expf(-s / v->tau);
        out += noise(e) * v->noise_amt * expf(-s / 0.002f);
        break;
    }
    case DRUM_SNARE: {
        float body = (0.6f * sinf(TWO_PI * v->f0 * s) + 0.35f * sinf(TWO_PI * v->f0 * (330.0f / 185.0f) * s))
                     * expf(-s / v->tau);
        float n = noise(e);
        t->noise_lp += 0.3f * (n - t->noise_lp);
        float hp = n - t->noise_lp;
        out = body + v->noise_amt * hp * expf(-s / v->tau2);
        break;
    }
    case DRUM_CLAP: {
        /* 状態変数フィルター（帯域通過）：coef = 2 sin(π fc / R)、q = 1 / Q */
        const float q = 0.6f;
        float n = noise(e);
        float high = n - t->bp_low - q * t->bp_band;
        t->bp_band += v->coef * high;
        t->bp_low += v->coef * t->bp_band;
        float env = 0.0f;
        for (int k = 0; k < 3; k++) {
            float d = s - v->spread * k;
            if (d >= 0.0f)
                env += expf(-d / 0.008f);
        }
        if (s >= 3.0f * v->spread)
            env += 0.7f * expf(-(s - 3.0f * v->spread) / v->tau2);
        out = 2.5f * t->bp_band * env;
        break;
    }
    case DRUM_HAT: {
        float n = noise(e);
        t->noise_lp += v->coef * (n - t->noise_lp);
        float hp1 = n - t->noise_lp;
        t->noise_hp += v->coef * (hp1 - t->noise_hp);
        float hp2 = hp1 - t->noise_hp;
        out = 1.6f * hp2 * expf(-s / v->tau);
        break;
    }
    default:
        break;
    }
    if (s >= v->length)
        t->active = false;
    return out * drum_level[which];
}

static float synth_voice(track_t *t)
{
    const voice_t *v = &t->v;
    float time = (float)t->pos / ENGINE_RATE;
    if (time >= v->length)
        t->active = false;
    float phase = TWO_PI * v->f0 * time;
    int harmonic = t->sound == BASS ? 2 : 3;
    float y = sinf(phase);
    if (harmonic * v->f0 < ENGINE_RATE / 2)
        y += v->coef * sinf(harmonic * phase);
    return 0.55f * y * fminf(1.0f, time * 500) * expf(-time / v->tau);
}

static float sample_voice(track_t *t)
{
    const voice_t *v = &t->v;
    const float *d = t->sample.data;
    double span = v->to - v->from;
    double len = span < 0 ? -span : span;
    if (!d || t->spos > len) {
        t->active = false;
        return 0.0f;
    }
    double x = v->from + (span < 0 ? -t->spos : t->spos);
    int k = (int)x;
    float a = (float)(x - k);
    float s0 = d[k];
    float s1 = (k + 1 < t->sample.frames) ? d[k + 1] : s0;
    float out = s0 + (s1 - s0) * a;
    if (v->tau > 0.0f)
        out *= expf(-((float)t->pos / ENGINE_RATE) / v->tau);
    t->spos += v->rate;
    return out;
}

/* ---- シーケンサー ---- */

static bool enabled_on_cycle(const step_t *v, uint32_t tick, int length)
{
    return v->on && v->chance && (v->every < 2 || (tick / length + 1) % v->every == 0);
}

/* Schedule a group of hits without moving the transport or changing the track sound. */
static void schedule_group(engine_t *e, int i, double start)
{
    const pattern_t *p = &e->patterns[e->current];
    int length = track_length(p, i);
    uint32_t tick = e->pattern_tick;
    step_t v = p->cells[i][tick % length];
    track_t *t = &e->tracks[i];
    t->remaining = 0;
    if (e->fill & (1u << i)) {
        if (!v.on)
            v = STEP_DEFAULT;
        v.on = true;
        v.every = 0;
        v.chance = 100;
        v.repeats = 2;
    }
    if (!enabled_on_cycle(&v, tick, length))
        return;
    e->chance_seed = e->chance_seed * 1664525u + 1013904223u;
    if ((e->chance_seed >> 16) % 100 >= v.chance)
        return;
    double frames = engine_step_frames(e);
    double end = e->next_step_at + frames + swing_delay(e, e->next_index + 1);
    const step_t *next = &p->cells[i][(tick + 1) % length];
    if (next->timing < 0 && enabled_on_cycle(next, tick + 1, length))
        end += frames * next->timing / 100.0;
    t->repeat = v;
    t->remaining = v.repeats;
    t->interval = fmax(1.0, (end - start) / v.repeats);
    t->repeat_at = start;
}

int engine_key(const engine_t *e, int degree)
{
    static const int scales[][7] = {{0}, {0,2,4,5,7,9,11}, {0,2,3,5,7,8,10}, {0,3,5,7,10}};
    int count = e->scale == 3 ? 5 : 7;
    int offset = e->scale ? 12 * (degree / count) + scales[e->scale][degree % count] : degree;
    return 12 * (e->octave + 1) + e->key + offset;
}

/* Find the nearest swung grid point, including the next loop's downbeat. */
int engine_record_position(engine_t *e, int track, step_t *note, int *pattern)
{
    *pattern = e->current;
    int tick = (int)e->pattern_tick, grid = e->quantize == 1 ? 2 : 1;
    double frames = engine_step_frames(e), best = 1e12;
    int target = 0;
    for (int i = tick > grid ? tick - grid : 0; i <= tick + 1; i++) {
        if (i % grid)
            continue;
        double diff = e->clock - (e->next_step_at + (i - tick) * frames +
                                  swing_delay(e, e->next_index + i - tick));
        if (fabs(diff) < fabs(best)) {
            best = diff;
            target = i;
        }
    }
    note->on = true;
    note->timing = e->quantize == 2 ? (int)lrint(fmax(-20, fmin(20, best * 100 / frames))) : 0;
    int local = target;
    if (e->mode && e->chain_len) {
        int length = e->patterns[e->current].length;
        if (target >= length) {
            int next = e->chain_pos + 1;
            if (next == e->chain_len && e->mode == 2)
                return -1;
            *pattern = e->chain[next % e->chain_len];
            local -= length;
        }
    } else if (e->selected != e->current && target >= tick) {
        int until_change = (ENGINE_BAR - e->next_index % ENGINE_BAR) % ENGINE_BAR;
        if (target - tick >= until_change) {
            *pattern = e->selected;
            local -= tick + until_change;
        }
    }
    int index = local % track_length(&e->patterns[*pattern], track);
    /* The player already heard this note. Do not double it at the next boundary. */
    if (target == tick) {
        e->tracks[track].played_live = true;
        e->tracks[track].early_at = -1;
    }
    return index;
}

void engine_realtime(engine_t *e, int status)
{
    if (e->sync != 2)
        return;
    if (status == 0xfa)
        engine_play(e);
    else if (status == 0xfc) {
        int current = e->current;
        engine_stop(e);
        e->current = current;
    } else if (status == 0xfb) {
        if (!e->next_index)
            engine_play(e);
        else
            e->playing = true;
    } else if (status == 0xf8 && e->playing) {
        /* Six MIDI pulses per sixteenth. Anchor interpolation to the incoming clock. */
        int phase = (int)(e->pulses++ - e->next_index * 6u);
        e->clock = e->next_step_at + phase * engine_step_frames(e) / 6.0;
    }
}

static bool switching(const engine_t *e)
{
    if (e->mode && e->chain_len)
        return e->pattern_tick >= (unsigned)e->patterns[e->current].length;
    return e->next_index % ENGINE_BAR == 0 && e->current != e->selected;
}

static void fire_due_steps(engine_t *e)
{
    while (e->clock >= e->next_step_at + swing_delay(e, e->next_index)) {
        bool change = switching(e);
        if (change) {
            if (e->mode && e->chain_len) {
                if (++e->chain_pos >= e->chain_len) {
                    e->chain_pos = 0;
                    if (e->mode == 2) {
                        engine_stop(e);
                        return;
                    }
                }
                e->current = e->chain[e->chain_pos];
            } else {
                e->current = e->selected;
            }
            e->pattern_tick = 0;
        }
        const pattern_t *p = &e->patterns[e->current];
        double frames = engine_step_frames(e);
        double start = e->next_step_at + swing_delay(e, e->next_index);
        double next = e->next_step_at + frames + swing_delay(e, e->next_index + 1);
        for (int i = 0; i < ENGINE_TRACKS; i++) {
            track_t *t = &e->tracks[i];
            int length = track_length(p, i);
            const step_t *row = p->cells[i];
            /* The first step after play or a pattern change cannot start before the boundary. */
            if (!t->played_live && (!t->early || change)) {
                int timing = row[e->pattern_tick % length].timing;
                schedule_group(e, i, start + (timing > 0 ? frames * timing / 100.0 : 0));
            }
            t->early = t->played_live = false;
            const step_t *upcoming = &row[(e->pattern_tick + 1) % length];
            t->early_at = upcoming->timing < 0 && enabled_on_cycle(upcoming, e->pattern_tick + 1, length)
                          ? next + frames * upcoming->timing / 100.0 : -1;
        }
        e->step = (int)(e->pattern_tick++ % p->length);
        e->next_index++;
        e->next_step_at += frames;
    }
}

void engine_render(engine_t *e, int16_t *out, int frames)
{
    int delay = (int)lrint(engine_step_frames(e) * 2.0);
    const float release = expf(-1.0f / (LIM_RELEASE_S * ENGINE_RATE));
    for (int i = 0; i < frames; i++) {
        if (e->playing && e->sync == 1 && e->midi && e->clock >= e->pulse_at) {
            e->midi(0xf8, 0, 0);
            e->pulse_at += engine_step_frames(e) / 6;
        }
        if (e->playing && (e->sync != 2 || e->pulses > e->next_index * 6u))
            fire_due_steps(e);

        mix_frame_t mix = {0};
        for (int k = 0; k < ENGINE_TRACKS; k++) {
            track_t *t = &e->tracks[k];
            if (e->playing && t->early_at >= 0 && e->clock >= t->early_at) {
                if (!switching(e)) {
                    schedule_group(e, k, t->early_at);
                    t->early = true;
                }
                t->early_at = -1;
            }
            if (e->playing && t->remaining > 0 && e->clock >= t->repeat_at) {
                hit(e, k, t->repeat, t->interval);
                t->remaining--;
                t->repeat_at += t->interval;
            }
            if (t->gate_left && (t->gate_left == 1 || silent(e, k)))
                engine_note_off(e, k);
            else if (t->gate_left)
                t->gate_left--;
            if (!t->active && !t->fx.low && !t->fx.high)
                continue;
            float v = 0;
            if (t->active) {
                v = engine_is_drum(t->sound) ? drum_voice(e, t->sound, t) :
                    t->sound == SAMPLER ? sample_voice(t) : synth_voice(t);
                if (t->chord) {
                    for (int j = 0; j < 2; j++) {
                        track_t *h = &e->harmony[k][j];
                        if (h->active) {
                            v += h->sound == SAMPLER ? sample_voice(h) : synth_voice(h);
                            h->pos++;
                        }
                    }
                    v *= 0.5f;
                }
                if (t->cut_left > 0) {
                    if (t->cut_left < 48)
                        v *= t->cut_left / 48.0f;
                    if (--t->cut_left == 0)
                        t->active = false;
                }
                t->pos++;
            }
            float g = t->volume / (float)ENGINE_VOLUME_MAX;
            if (!silent(e, k) && t->sound != MIDI_OUT)
                fx_channel(&t->fx, v * g * g * t->gain, &mix);
            else
                t->fx.low = t->fx.high = 0;
        }
        if (e->rack)
            fx_returns(e->rack, &mix, delay, e->held_fx);
        float left = mix.dry[0] * MASTER_GAIN;
        float right = mix.dry[1] * MASTER_GAIN;
        /* One limiter gain preserves stereo placement. */
        float peak = fmaxf(fabsf(left), fabsf(right));
        e->lim_env = fmaxf(peak, e->lim_env * release);
        if (e->lim_env > ENGINE_LIMIT) {
            float gain = ENGINE_LIMIT / e->lim_env;
            left *= gain;
            right *= gain;
        }
        if (e->capture && e->captured < e->capture_limit)
            e->capture[e->captured++] = (left + right) * 0.5f;
        out[2 * i] = (int16_t)lrintf(left * 32767.0f);
        out[2 * i + 1] = (int16_t)lrintf(right * 32767.0f);

        if (e->playing && (e->sync != 2 || e->clock + 1.0 < e->next_step_at +
                ((int)e->pulses - (int)e->next_index * 6) * engine_step_frames(e) / 6.0))
            e->clock += 1.0;
    }
}
