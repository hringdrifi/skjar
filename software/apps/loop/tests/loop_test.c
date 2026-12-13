/* skjar-loop のエンジン・プロジェクト・.wav のテスト（ctest、build_windows.py --test） */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/engine.h"
#include "../src/loop_leds.h"
#include "../src/pattern_edit.h"
#include "../src/project.h"
#include "../src/sample.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

/* engine_render を 1 フレームずつ呼び、トラック t が鳴り始めたフレームを集める */
static int trigger_frames(engine_t *e, int t, int frames, int *out, int max)
{
    int n = 0;
    int16_t buf[2];
    uint32_t seen = e->tracks[t].triggers;
    for (int i = 0; i < frames; i++) {
        engine_render(e, buf, 1);
        if (e->tracks[t].triggers != seen) {
            seen = e->tracks[t].triggers;
            if (n < max)
                out[n++] = i;
        }
    }
    return n;
}

static void test_timing(void)
{
    engine_t e;
    engine_init(&e);
    e.tempo = 120;                      /* 1 ステップ = 6000 フレーム */
    e.patterns[0].cells[DRUM_KICK][0].on = true;
    e.patterns[0].cells[DRUM_KICK][1].on = true;
    e.patterns[0].cells[DRUM_KICK][4].on = true;
    CHECK(fabs(engine_step_frames(&e) - 6000.0) < 1e-9);
    engine_play(&e);
    int at[8];
    int n = trigger_frames(&e, DRUM_KICK, 6000 * 16 + 10, at, 8);
    CHECK(n == 4);                      /* 0、1、4 と、次の小節の 0 */
    CHECK(at[0] == 0);
    CHECK(at[1] == 6000);
    CHECK(at[2] == 24000);
    CHECK(at[3] == 96000);
    CHECK(e.step == 0);
}

static void test_swing(void)
{
    engine_t e;
    engine_init(&e);
    e.tempo = 120;
    engine_set_swing(&e, 75);           /* 裏の 16 分が、組の 75 % の所 → 3000 フレーム遅れる */
    CHECK(fabs(engine_step_offset(&e, 1) - 9000.0) < 1e-9);
    CHECK(fabs(engine_step_offset(&e, 2) - 12000.0) < 1e-9);
    e.patterns[0].cells[DRUM_HAT][1].on = true;
    e.patterns[0].cells[DRUM_HAT][2].on = true;
    engine_play(&e);
    int at[4];
    int n = trigger_frames(&e, DRUM_HAT, 13000, at, 4);
    CHECK(n == 2);
    CHECK(at[0] == 9000);
    CHECK(at[1] == 12000);
    engine_set_swing(&e, 10);
    CHECK(e.swing == ENGINE_SWING_MIN);
    engine_set_tempo(&e, 999);
    CHECK(e.tempo == ENGINE_TEMPO_MAX);
}

static void test_limiter_and_mute(void)
{
    engine_t e;
    engine_init(&e);
    engine_set_sound(&e, 4, SAMPLER);
    for (int t = 0; t < ENGINE_DRUMS; t++) {
        e.tracks[t].volume = ENGINE_VOLUME_MAX;
        for (int s = 0; s < ENGINE_STEPS; s++)
            e.patterns[0].cells[t][s].on = true;
    }
    /* 大きいサンプル（矩形波）も重ねる */
    float *sq = malloc(sizeof(float) * ENGINE_RATE);
    for (int i = 0; i < ENGINE_RATE; i++)
        sq[i] = (i / 50) % 2 ? 1.0f : -1.0f;
    free(engine_set_sample(&e, 4, sq, ENGINE_RATE));
    e.tracks[4].volume = ENGINE_VOLUME_MAX;
    e.patterns[0].cells[4][0].on = true;
    engine_set_tempo(&e, ENGINE_TEMPO_MAX);
    engine_play(&e);
    static int16_t buf[2 * 48000];
    engine_render(&e, buf, 48000);
    int peak = 0;
    double energy = 0.0;
    for (int i = 0; i < 2 * 48000; i++) {
        int v = abs(buf[i]);
        if (v > peak)
            peak = v;
        energy += (double)buf[i] * buf[i];
    }
    CHECK(peak <= (int)(ENGINE_LIMIT * 32767.0f) + 1);
    CHECK(peak > 20000);                /* ちゃんと鳴っている */
    CHECK(energy > 0.0);

    /* 全部ミュートすると、鳴らしても無音 */
    for (int t = 0; t < ENGINE_TRACKS; t++)
        e.tracks[t].mute = true;
    engine_render(&e, buf, 48000);      /* リミッターが戻るまで */
    engine_render(&e, buf, 4800);
    int loud = 0;
    for (int i = 0; i < 2 * 4800; i++)
        if (buf[i] != 0)
            loud++;
    CHECK(loud == 0);
    engine_free(&e);
}

static void test_empty_sample_track(void)
{
    engine_t e;
    engine_init(&e);
    engine_set_sound(&e, 5, SAMPLER);
    e.patterns[0].cells[5][0].on = true;
    engine_play(&e);
    int16_t buf[2 * 256];
    engine_render(&e, buf, 256);
    CHECK(e.tracks[5].triggers == 1);   /* 数える（画面）が、声は出さない */
    CHECK(!e.tracks[5].active);
    for (int i = 0; i < 512; i++)
        CHECK(buf[i] == 0);
}

static void test_project_roundtrip(void)
{
    const char *file = "loop-test.conf";
    engine_t a, b;
    project_paths_t pa, pb;
    memset(pa, 0, sizeof pa);
    engine_init(&a);
    engine_default_pattern(&a);
    a.patterns[0].length = 64;
    a.patterns[0].cells[1][63].on = true;
    a.patterns[0].cells[1][63].note = 71;
    engine_set_sound(&a, 1, MIDI_OUT);
    engine_set_param(&a, 1, 0, 16);
    a.tempo = 97;
    a.swing = 61;
    a.tracks[2].mute = true;
    a.tracks[3].volume = 35;
    a.patterns[0].cells[6][15].on = true;
    engine_set_param(&a, DRUM_KICK, 0, 70);
    engine_set_param(&a, 6, 0, -5);
    engine_set_param(&a, 6, 3, 1);
    snprintf(pa[6], PROJECT_PATH_MAX, "/home/pi/Recordings/loop-20261212-101500.wav");
    CHECK(project_save(file, &a, pa));

    engine_init(&b);
    CHECK(project_load(file, &b, pb));
    CHECK(b.patterns[0].length == 64);
    CHECK(b.patterns[0].cells[1][63].note == 71);
    CHECK(b.tracks[1].sound == MIDI_OUT && b.tracks[1].param[0] == 16);
    CHECK(b.tempo == 97);
    CHECK(b.swing == 61);
    CHECK(b.tracks[2].mute);
    CHECK(!b.tracks[1].mute);
    CHECK(b.tracks[3].volume == 35);
    for (int t = 0; t < ENGINE_TRACKS; t++)
        for (int s = 0; s < ENGINE_STEPS; s++)
            CHECK(a.patterns[0].cells[t][s].on == b.patterns[0].cells[t][s].on);
    CHECK(strcmp(pb[6], pa[6]) == 0);
    CHECK(b.tracks[DRUM_KICK].param[0] == 70);
    CHECK(b.tracks[DRUM_KICK].param[1] == 50);
    CHECK(b.tracks[6].param[0] == -5);
    CHECK(b.tracks[6].param[3] == 1);
    CHECK(pb[5][0] == '\0');
    remove(file);

    engine_init(&b);
    CHECK(!project_load("no-such-loop.conf", &b, pb));
    CHECK(b.tempo == 120);
}

static void test_wav(void)
{
    const char *file = "loop-test.wav";
    /* 24 kHz で書いた 1 kHz の正弦波を読むと、48 kHz の倍の長さになる */
    int n = 2400;
    float *src = malloc(sizeof(float) * (size_t)n);
    for (int i = 0; i < n; i++)
        src[i] = 0.5f * sinf(6.2831853f * 1000.0f * i / 24000.0f);
    CHECK(sample_save_wav(file, src, n, 24000));
    int frames = 0;
    float *got = sample_load_wav(file, &frames);
    CHECK(got != NULL);
    CHECK(frames == 2 * n - 1);
    if (got) {
        /* 48 kHz での値が、元の正弦波とそろう（補間の誤差まで）。ピークは −1 dBFS（0.89）にそろう */
        double err = 0.0;
        for (int i = 0; i < frames; i++) {
            double want = 0.89 * sin(6.2831853 * 1000.0 * i / 48000.0);
            double d = fabs(got[i] - want);
            if (d > err)
                err = d;
        }
        CHECK(err < 0.02);
    }
    free(got);
    free(src);
    remove(file);
    CHECK(sample_load_wav("no-such-loop.wav", &frames) == NULL);
}

static void test_trim(void)
{
    float buf[1000];
    for (int i = 0; i < 1000; i++)
        buf[i] = i < 400 ? 0.0001f : 0.25f * ((i % 2) ? 1.0f : -1.0f);
    int n = sample_trim_normalize(buf, 1000);
    CHECK(n == 600 + ENGINE_RATE / 1000);      /* 1 ms 前から */
    float peak = 0.0f;
    for (int i = 0; i < n; i++)
        if (fabsf(buf[i]) > peak)
            peak = fabsf(buf[i]);
    CHECK(fabsf(peak - 0.89f) < 1e-4f);
    float silent[100] = { 0 };
    CHECK(sample_trim_normalize(silent, 100) == 0);
}

static void test_names(void)
{
    struct tm local = { .tm_year = 126, .tm_mon = 11, .tm_mday = 12, .tm_hour = 10, .tm_min = 15, .tm_isdst = -1 };
    char name[SAMPLE_NAME_MAX];
    CHECK(sample_new_name("loop-test-nonexistent-dir", mktime(&local), name, sizeof name));
    CHECK(strcmp(name, "loop-20261212-101500.wav") == 0);
    CHECK(strcmp(sample_basename("/a/b/c.wav"), "c.wav") == 0);
    CHECK(strcmp(sample_basename("C:\\x\\y.wav"), "y.wav") == 0);
    CHECK(strcmp(sample_basename("z.wav"), "z.wav") == 0);
    CHECK(strcmp(engine_track_name(0), "KICK") == 0);
    CHECK(strcmp(engine_track_name(MIDI_OUT), "MIDI OUT") == 0);
}

/* トラック t を 1 回だけ鳴らして、frames 個の音（左）を out に入れる */
static void render_hit(engine_t *e, int t, float *out, int frames)
{
    static int16_t buf[2 * 512];
    engine_trigger(e, t);
    for (int done = 0; done < frames;) {
        int n = frames - done < 512 ? frames - done : 512;
        engine_render(e, buf, n);
        for (int i = 0; i < n; i++)
            out[done + i] = buf[2 * i] / 32768.0f;
        done += n;
    }
}

/* 区間 [a, b) で、0 を上に横切る回数 */
static int upward_crossings(const float *x, int a, int b)
{
    int n = 0;
    for (int i = a + 1; i < b; i++)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
            n++;
    return n;
}

/* 最後に |x| が thr を超えたフレーム */
static int last_above(const float *x, int frames, float thr)
{
    int last = -1;
    for (int i = 0; i < frames; i++)
        if (fabsf(x[i]) > thr)
            last = i;
    return last;
}

static void test_params(void)
{
    engine_t e;
    engine_init(&e);
    const int expected[] = { DRUM_KICK, DRUM_SNARE, DRUM_CLAP, DRUM_HAT, BASS, LEAD, SAMPLER, MIDI_OUT };
    for (int i = 0; i < ENGINE_TRACKS; i++)
        CHECK(e.tracks[i].sound == expected[i]);
    /* 初めの値と、範囲 */
    CHECK(engine_param_count(DRUM_KICK) == 3);
    CHECK(engine_param_count(DRUM_HAT) == 2);
    CHECK(engine_param_count(SAMPLER) == 4);
    CHECK(engine_param_def(DRUM_HAT, 2) == NULL);
    CHECK(strcmp(engine_param_def(DRUM_SNARE, 2)->name, "SNAPPY") == 0);
    CHECK(e.tracks[DRUM_KICK].param[0] == 50);
    CHECK(e.tracks[6].param[2] == 100);         /* サンプルの DECAY は切らない */
    engine_set_sound(&e, 4, SAMPLER);
    engine_set_param(&e, 4, 0, 99);
    CHECK(e.tracks[4].param[0] == 12);
    engine_set_param(&e, 4, 0, -99);
    CHECK(e.tracks[4].param[0] == -12);
    char txt[24];
    engine_param_text(4, 0, 3, txt, sizeof txt);
    CHECK(strcmp(txt, "+3 st") == 0);
    engine_param_text(4, 3, 1, txt, sizeof txt);
    CHECK(strcmp(txt, "ON") == 0);
    engine_param_text(4, 2, 100, txt, sizeof txt);
    CHECK(strcmp(txt, "OFF") == 0);
    engine_param_text(DRUM_KICK, 1, 70, txt, sizeof txt);
    CHECK(strcmp(txt, "70") == 0);

    /* KICK の TUNE：1 オクターブ上げると、終わりのほう（高さが落ち着いた所）の周期が半分になる */
    static float x[ENGINE_RATE];
    engine_init(&e);
    e.tracks[DRUM_KICK].param[1] = 100;         /* 長く鳴らす */
    render_hit(&e, DRUM_KICK, x, ENGINE_RATE / 2);
    int low = upward_crossings(x, 9600, 24000);         /* 0.2〜0.5 秒 */
    engine_init(&e);
    e.tracks[DRUM_KICK].param[1] = 100;
    e.tracks[DRUM_KICK].param[0] = 100;
    render_hit(&e, DRUM_KICK, x, ENGINE_RATE / 2);
    int high = upward_crossings(x, 9600, 24000);
    CHECK(low >= 12 && low <= 15);              /* 45 Hz × 0.3 秒 ≒ 13.5 */
    CHECK(high >= 2 * low - 2 && high <= 2 * low + 2);

    /* HAT の DECAY：大きくすると長く鳴る（開いたハット） */
    engine_init(&e);
    render_hit(&e, DRUM_HAT, x, ENGINE_RATE);
    int closed = last_above(x, ENGINE_RATE, 0.01f);
    engine_init(&e);
    e.tracks[DRUM_HAT].param[1] = 100;
    render_hit(&e, DRUM_HAT, x, ENGINE_RATE);
    int open = last_above(x, ENGINE_RATE, 0.01f);
    CHECK(closed > 0 && open > 3 * closed);

    /* SNARE の SNAPPY 0 は胴の音だけ（雑音がないので、0.3 秒あとは静か） */
    engine_init(&e);
    e.tracks[DRUM_SNARE].param[2] = 0;
    render_hit(&e, DRUM_SNARE, x, ENGINE_RATE / 2);
    CHECK(last_above(x, ENGINE_RATE / 2, 0.01f) < ENGINE_RATE * 3 / 10);
}

static void test_sample_params(void)
{
    /* 0〜1 へ上がる 1000 フレームの傾き */
    engine_t e;
    engine_init(&e);
    engine_set_sound(&e, 4, SAMPLER);
    float *ramp = malloc(sizeof(float) * 1000);
    for (int i = 0; i < 1000; i++)
        ramp[i] = i / 1000.0f;
    free(engine_set_sample(&e, 4, ramp, 1000));
    e.tracks[4].volume = ENGINE_VOLUME_MAX;
    static float x[4000];

    render_hit(&e, 4, x, 4000);
    int len = last_above(x, 4000, 1e-4f);
    CHECK(len >= 990 && len <= 1000);           /* 元の長さ */
    CHECK(x[500] > x[100]);                     /* 上がっていく */
    float full900 = x[900];

    e.tracks[4].param[0] = 12;                  /* 1 オクターブ上：半分の長さ */
    render_hit(&e, 4, x, 4000);
    len = last_above(x, 4000, 1e-4f);
    CHECK(len >= 490 && len <= 500);
    e.tracks[4].param[0] = 0;

    e.tracks[4].param[3] = 1;                   /* 逆から：下がっていく */
    render_hit(&e, 4, x, 4000);
    CHECK(x[100] > x[500]);
    e.tracks[4].param[3] = 0;

    e.tracks[4].param[1] = 50;                  /* 頭を半分削る：始めから 0.5 くらい、長さは半分 */
    render_hit(&e, 4, x, 4000);
    CHECK(last_above(x, 4000, 1e-4f) <= 500);
    CHECK(x[0] > 0.2f);
    e.tracks[4].param[1] = 0;

    e.tracks[4].param[2] = 0;                   /* DECAY 0：τ 30 ms で絞る（900 フレームで exp(−0.625) ≒ 0.54 倍） */
    render_hit(&e, 4, x, 4000);
    CHECK(fabsf(x[900] / full900 - 0.535f) < 0.03f);
    engine_free(&e);
}

static int events, status, pitch, vel;

static void capture(int st, int note, int velocity)
{
    events++;
    status = st;
    pitch = note;
    vel = velocity;
}

static void test_loop(void)
{
    engine_t e;
    int at[4];
    for (int len = 16; len <= ENGINE_STEPS; len += 16) {
        engine_init(&e);
        e.patterns[0].length = len;
        e.patterns[0].cells[7][len - 1].on = e.patterns[0].cells[7][0].on = true;
        engine_play(&e);
        CHECK(trigger_frames(&e, 7, len * 6000 + 1, at, 4) == 3);
        CHECK(at[1] == (len - 1) * 6000 && at[2] == len * 6000);
    }
    engine_init(&e);
    e.midi = capture;
    engine_set_sound(&e, 6, MIDI_OUT);
    e.patterns[0].cells[6][0].on = true;
    e.patterns[0].cells[6][0].note = 65;
    engine_play(&e);
    int16_t buf[2 * 4500];
    engine_render(&e, buf, 4499);
    CHECK(events == 1 && status == 0x96 && pitch == 65 && vel == 101);
    engine_render(&e, buf, 1);
    CHECK(events == 2 && status == 0x86 && pitch == 65 && vel == 0);
    engine_trigger(&e, 6);
    engine_stop(&e);
    CHECK(events == 4 && status == 0x86);
    e.tracks[6].mute = true;
    engine_trigger(&e, 6);
    CHECK(events == 4);
    e.tracks[6].mute = false;
    engine_trigger(&e, 6);
    engine_set_sound(&e, 6, BASS);
    CHECK(events == 6 && status == 0x86);
    for (int sound = BASS; sound <= LEAD; sound++) {
        engine_set_sound(&e, 6, sound);
        engine_note(&e, 6, 69);
        engine_render(&e, buf, 512);
        CHECK(fabs(e.tracks[6].v.f0 - (sound == BASS ? 110 : 440)) < 0.01);
        CHECK(buf[200] != 0);
    }
    engine_set_sound(&e, 0, SAMPLER);
    float *data = calloc(64, sizeof(float));
    CHECK(engine_set_sample(&e, 0, data, 64) == NULL);
    engine_note(&e, 0, 72);
    CHECK(e.tracks[0].v.rate == 2.0);
    engine_free(&e);
}

static void test_patterns(void)
{
    engine_t e;
    engine_init(&e);
    e.patterns[0].length = 64;
    e.patterns[0].cells[0][16].on = true;
    e.patterns[15].cells[1][0].on = true;
    engine_play(&e);
    int at[12];
    trigger_frames(&e, 0, 1, at, 12);
    engine_select(&e, 15);
    CHECK(e.current == 0 && e.selected == 15);
    CHECK(trigger_frames(&e, 1, 96000, at, 12) == 1);
    CHECK(at[0] == 95999 && e.step == 0 && e.current == 15);
    CHECK(e.tracks[0].triggers == 0);
    engine_select(&e, 3);
    engine_stop(&e);
    CHECK(e.current == 3);
    engine_select(&e, 16);
    CHECK(e.selected == 3);
}

static void test_step_detail(void)
{
    engine_t e;
    engine_init(&e);
    step_t *v = &e.patterns[0].cells[0][0];
    *v = (step_t){.on=true, .note=57, .velocity=64, .gate=50, .chance=100, .repeats=4};
    e.swing = 60;
    int at[10];
    engine_play(&e);
    CHECK(trigger_frames(&e, 0, 7200, at, 10) == 4);
    CHECK(at[0] == 0 && at[1] == 1800 && at[2] == 3600 && at[3] == 5400);
    CHECK(!e.tracks[0].active);
    CHECK(fabs(e.tracks[0].gain - 64.0 / 127) < 0.001);
    v->chance = 0;
    engine_play(&e);
    CHECK(trigger_frames(&e, 0, 7200, at, 10) == 0);
    engine_set_sound(&e, 0, MIDI_OUT);
    e.midi = capture;
    events = 0;
    v->chance = 100;
    engine_play(&e);
    trigger_frames(&e, 0, 899, at, 10);
    CHECK(events == 1 && pitch == 57 && vel == 51);
    trigger_frames(&e, 0, 1, at, 10);
    CHECK(events == 2 && status == 0x80);
    trigger_frames(&e, 0, 6300, at, 10);
    CHECK(events == 8);
}

static void test_edit(void)
{
    engine_t e;
    engine_init(&e);
    pattern_t *a = &e.patterns[0], *b = &e.patterns[1];
    history_t history = {0};
    pattern_clip_t clip = {0};
    a->length = 64;
    a->cells[7][63] = (step_t){.on=true, .note=80, .velocity=55, .gate=65, .chance=70, .repeats=3};
    CHECK(!paste_pattern(&clip, b, 1, 0));
    copy_pattern(&clip, a, COPY_STEP, 7, 63);
    CHECK(paste_pattern(&clip, b, 1, 0));
    CHECK(b->cells[1][0].repeats == 3 && b->cells[1][0].chance == 70);
    copy_pattern(&clip, a, COPY_BAR, 0, 48);
    CHECK(paste_pattern(&clip, b, 1, 0));
    CHECK(b->cells[7][15].note == 80 && !b->cells[1][0].on);
    copy_pattern(&clip, a, COPY_TRACK, 7, 0);
    CHECK(paste_pattern(&clip, b, 2, 0));
    CHECK(b->cells[2][63].gate == 65);
    remember_pattern(&history, b);
    copy_pattern(&clip, a, COPY_PATTERN, 0, 0);
    a->cells[7][63].velocity = 9;
    CHECK(paste_pattern(&clip, b, 0, 0));
    CHECK(b->length == 64 && b->cells[7][63].velocity == 55);
    CHECK(restore_pattern(&history, b, false) && b->length == 16);
    CHECK(restore_pattern(&history, b, true) && b->length == 64);
    for (int i = 0; i < HISTORY_DEPTH + 2; i++) {
        remember_pattern(&history, b);
        b->cells[0][0].note = (uint8_t)i;
    }
    for (int i = 0; i < HISTORY_DEPTH; i++)
        CHECK(restore_pattern(&history, b, false));
    CHECK(!restore_pattern(&history, b, false) && b->cells[0][0].note == 1);
    remember_pattern(&history, b);
    CHECK(!restore_pattern(&history, b, true));
}

static void test_bank_file(void)
{
    const char *file = "loop-test-bank.conf";
    engine_t e;
    project_paths_t paths = {0};
    engine_init(&e);
    engine_select(&e, 15);
    e.patterns[15].length = 128;
    e.patterns[15].lengths[5] = 13;
    step_t *last = &e.patterns[15].cells[7][127];
    e.mode = 2;
    e.chain_len = 2;
    e.chain[1] = 15;
    e.scale = 2;
    e.octave = 3;
    e.key = 8;
    e.quantize = 2;
    e.chord = last->chord = 2;
    last->slice = 7;
    e.tracks[5].trim_in = 128;
    e.tracks[5].trim_out = 47123;
    e.tracks[5].choke = 4;
    for (int i = 0; i < FX_COUNT; i++)
        fx_set(&e.tracks[5].fx, i, i == FX_PAN ? -85 : 25 + i);
    e.held_fx = 31;
    last->timing = -17;
    last->every = 4;
    last->lock_sound = SAMPLER;
    last->lock_mask = 11;
    last->locks[0] = -9;
    last->locks[1] = 85;
    last->locks[3] = 1;
    e.patterns[15].cells[7][63] = (step_t){.on=true, .note=70, .velocity=63, .gate=10, .chance=15, .repeats=8};
    CHECK(project_save(file, &e, paths));
    engine_init(&e);
    CHECK(project_load(file, &e, paths));
    step_t v = e.patterns[15].cells[7][63];
    CHECK(e.selected == 15 && e.current == 15 && e.patterns[15].length == 128);
    CHECK(last->chord == 2 && e.scale == 2 && e.key == 8 && e.octave == 3 && e.quantize == 2);
    CHECK(e.mode == 2 && e.chain_len == 2 && e.chain[1] == 15 && e.chord == 2);
    CHECK(e.patterns[15].lengths[5] == 13 && last->timing == -17 && last->every == 4);
    CHECK(e.held_fx == 0 && e.tracks[5].fx.low_coef > 0);
    for (int i = 0; i < FX_COUNT; i++)
        CHECK(e.tracks[5].fx.value[i] == (i == FX_PAN ? -85 : 25 + i));
    CHECK(last->slice == 7 && e.tracks[5].choke == 4);
    CHECK(e.tracks[5].trim_in == 128 && e.tracks[5].trim_out == 47123);
    CHECK(last->lock_sound == SAMPLER && last->lock_mask == 11);
    CHECK(last->locks[0] == -9 && last->locks[1] == 85 && last->locks[3] == 1);
    CHECK(v.on && v.note == 70 && v.velocity == 63 && v.gate == 10 && v.chance == 15 && v.repeats == 8);
    FILE *f = fopen(file, "w");
    CHECK(f != NULL);
    if (!f)
        return;
    fprintf(f, "length=32\ntrack1.steps=x..x\ntrack1.notes=45%0126d\n", 0);
    fprintf(f, "patternB.8.1=1,199,0,-1,114,0\npatternZ.8.1=1,1,1,1,1,1\n");
    fclose(f);
    engine_init(&e);
    CHECK(project_load(file, &e, paths));
    CHECK(e.patterns[0].length == 32 && e.patterns[0].cells[0][3].on);
    CHECK(e.patterns[0].cells[0][0].note == 69 && e.patterns[0].cells[0][0].velocity == 127);
    v = e.patterns[1].cells[7][0];
    CHECK(v.note == 127 && v.velocity == 1 && !v.gate && v.chance == 100 && v.repeats == 1);
    remove(file);
}

static void test_rhythm(void)
{
    engine_t e;
    engine_init(&e);
    pattern_t *p = &e.patterns[0];
    p->lengths[0] = 5;
    p->cells[0][0].on = true;
    p->cells[0][0].every = 4;
    int at[32] = {0};
    engine_play(&e);
    CHECK(trigger_frames(&e, 0, 36 * 6000, at, 32) == 2);
    CHECK(at[0] == 15 * 6000 && at[1] == 35 * 6000);
    engine_init(&e);
    e.swing = 60;
    p->cells[0][0].on = p->cells[0][1].on = p->cells[0][2].on = true;
    p->cells[0][0].timing = -10;
    p->cells[0][1].timing = -20;
    p->cells[0][1].repeats = 2;
    p->cells[0][2].timing = 10;
    engine_play(&e);
    CHECK(trigger_frames(&e, 0, 16 * 6000 + 1, at, 32) == 5);
    CHECK(at[0] == 0 && at[1] == 6000 && at[2] == 9000 && at[3] == 12600);
    CHECK(at[4] == 95400);
    engine_play(&e);
    trigger_frames(&e, 0, 1, at, 32);
    engine_select(&e, 1);
    CHECK(trigger_frames(&e, 0, 16 * 6000, at, 32) == 3);
    CHECK(e.current == 1 && e.pattern_tick == 1);

    /* An inactive step with negative timing must not cut short the preceding ratchet. */
    engine_init(&e);
    p->cells[0][0].on = true;
    p->cells[0][0].repeats = 8;
    p->cells[0][1].timing = -20;
    engine_play(&e);
    CHECK(trigger_frames(&e, 0, 6000, at, 32) == 8 && at[7] == 5250);
}

static void test_locks(void)
{
    engine_t e;
    engine_init(&e);
    engine_set_sound(&e, 4, SAMPLER);
    step_t v = STEP_DEFAULT;
    v.lock_mask = 3;
    v.lock_sound = SAMPLER;
    v.locks[0] = -12;
    v.locks[1] = 25;
    engine_set_sample(&e, 4, calloc(100, sizeof(float)), 100);
    engine_preview(&e, 4, v);
    CHECK(e.tracks[4].v.from == 25 && e.tracks[4].v.rate == 0.5);
    CHECK(e.tracks[4].param[0] == 0 && e.tracks[4].param[1] == 0);
    engine_trigger(&e, 4);
    CHECK(e.tracks[4].v.from == 0 && e.tracks[4].v.rate == 1);
    engine_preview(&e, 0, v);
    CHECK(e.tracks[0].v.f0 == 45);
    v.lock_sound = DRUM_KICK;
    v.locks[0] = 100;
    v.on = true;
    e.patterns[0].cells[0][0] = v;
    engine_play(&e);
    int16_t buf[2];
    engine_render(&e, buf, 1);
    CHECK(e.tracks[0].v.f0 == 90 && e.tracks[0].param[0] == 50);
    engine_free(&e);
}

static void test_range_edit(void)
{
    pattern_t p = {.length = 128};
    p.cells[5][127] = STEP_DEFAULT;
    p.cells[5][127].note = 73;
    p.cells[5][127].timing = -7;
    shift_steps(&p, 5, 110, 127, 1);
    CHECK(p.cells[5][110].note == 73 && p.cells[5][110].timing == -7);
    shift_steps(&p, 5, 110, 127, -1);
    CHECK(p.cells[5][127].note == 73 && p.cells[5][110].note == 0);
    uint32_t seed = 1;
    random_steps(&p, -1, 0, 127, 100, &seed);
    random_steps(&p, 5, 119, 127, 0, &seed);
    CHECK(p.cells[5][118].on && !p.cells[5][119].on && !p.cells[5][127].on);
    CHECK(p.cells[4][127].on && p.cells[5][127].timing == -7);
    p.lengths[5] = 37;
    pattern_clip_t clip;
    copy_pattern(&clip, &p, COPY_TRACK, 5, 0);
    CHECK(paste_pattern(&clip, &p, 2, 0) && track_length(&p, 2) == 37);
}

static void test_slices(void)
{
    engine_t e;
    engine_init(&e);
    float *data[8], *old[8];
    for (int t = 0; t < 8; t++) {
        data[t] = malloc(101 * sizeof(float));
        for (int j = 0; j < 101; j++)
            data[t][j] = j / 101.0f;
    }
    engine_map_slices(&e, data, 101, 5, 100, old);
    int last = 5;
    for (int i = 0; i < 8; i++) {
        CHECK(old[i] == NULL && e.tracks[i].sound == SAMPLER);
        engine_trigger(&e, i);
        CHECK(e.tracks[i].v.from == last);
        last = (int)e.tracks[i].v.to + 1;
    }
    CHECK(last == 100);
    track_t *t = &e.tracks[0];
    t->trim_in = 10;
    t->trim_out = 90;
    step_t v = STEP_DEFAULT;
    v.slice = 3;
    engine_preview(&e, 0, v);
    CHECK(t->v.from == 30 && t->v.to == 39);
    int16_t out[22];
    engine_render(&e, out, 11);
    CHECK(!t->active);
    engine_set_param(&e, 0, 3, 1);
    engine_set_param(&e, 0, 1, 50);
    engine_preview(&e, 0, v);
    CHECK(t->v.from == 39 && t->v.to == 35);
    t->trim_out = 11;
    CHECK(!engine_region(t, 1, &last, &last));
    engine_trigger(&e, 0);
    CHECK(t->v.from == 10 && t->v.to == 10);
    engine_free(&e);
}

static void test_capture_and_choke(void)
{
    engine_t e;
    engine_init(&e);
    e.tracks[0].choke = e.tracks[1].choke = 2;
    e.tracks[2].choke = 3;
    engine_trigger(&e, 0);
    engine_trigger(&e, 2);
    e.tracks[1].mute = true;
    engine_trigger(&e, 1);
    CHECK(e.tracks[0].active);
    e.tracks[1].mute = false;
    engine_trigger(&e, 1);
    CHECK(!e.tracks[0].active && e.tracks[2].active && e.tracks[1].active);
    float rec[257] = {0};
    rec[256] = 7;
    int16_t out[600];
    engine_start_capture(&e, rec, 256);
    engine_render(&e, out, 300);
    CHECK(engine_stop_capture(&e) == 256 && rec[256] == 7);
    float peak = 0;
    for (int i = 0; i < 256; i++) {
        CHECK(fabsf(rec[i] - out[2*i] / 32767.0f) < 0.00004f);
        peak = fmaxf(peak, fabsf(rec[i]));
    }
    CHECK(peak > 0.01f && peak < 0.891f);
    engine_start_capture(&e, rec, 256);
    engine_render(&e, out, 12);
    CHECK(engine_stop_capture(&e) == 12);
    engine_render(&e, out, 100);
    CHECK(e.captured == 12);
    engine_set_sound(&e, 0, MIDI_OUT);
    e.midi = capture;
    events = 0;
    engine_trigger(&e, 0);
    engine_trigger(&e, 1);
    CHECK(events == 2 && status == 0x80 && !e.tracks[0].gate_left);
    events = 0;
}

static void test_fx(void)
{
    engine_t e;
    engine_init(&e);
    engine_set_sound(&e, 4, SAMPLER);
    e.rack = fx_create();
    CHECK(e.rack != NULL);
    if (!e.rack)
        return;
    track_t *t = &e.tracks[4];
    float *impulse = calloc(20, sizeof(float));
    impulse[0] = 0.6f;
    engine_set_sample(&e, 4, impulse, 20);
    static int16_t buf[2 * 24000];
    float mono[16];
    engine_trigger(&e, 4);
    engine_render(&e, buf, 20);
    int dry = buf[0];
    CHECK(dry > 0 && dry == buf[1]);
    fx_set(&t->fx, FX_PAN, 100);
    engine_start_capture(&e, mono, 16);
    engine_trigger(&e, 4);
    engine_render(&e, buf, 20);
    engine_stop_capture(&e);
    CHECK(buf[0] == 0 && buf[1] == dry);
    CHECK(fabs(mono[0] - dry / 65534.0) < 0.0001);
    fx_set(&t->fx, FX_PAN, -100);
    fx_set(&t->fx, FX_DELAY, 100);
    engine_trigger(&e, 4);
    engine_render(&e, buf, 12001);
    CHECK(buf[0] == dry && buf[1] == 0);
    CHECK(buf[23998] == 0 && buf[24000] > 0 && buf[24001] == 0);
    fx_set(&t->fx, FX_PAN, 0);
    fx_set(&t->fx, FX_DELAY, 0);
    fx_set(&t->fx, FX_ROOM, 100);
    engine_trigger(&e, 4);
    engine_render(&e, buf, 4000);
    CHECK(buf[2 * 1223] != 0 && buf[2 * 1223 + 1] == 0);
    CHECK(buf[2 * 1252 + 1] != 0);
    engine_free(&e);

    channel_fx_t fx = {0};
    mix_frame_t mix = {0};
    fx_set(&fx, FX_LOW, 90);
    fx_channel(&fx, 1, &mix);
    CHECK(mix.dry[0] > 0 && mix.dry[0] < 0.1f);
    fx_set(&fx, FX_LOW, 0);
    fx_set(&fx, FX_HIGH, 70);
    for (int i = 0; i < 500; i++) {
        mix = (mix_frame_t){0};
        fx_channel(&fx, 1, &mix);
    }
    CHECK(fabsf(mix.dry[0]) < 0.0001f);
    fx_set(&fx, FX_HIGH, 0);
    fx_set(&fx, FX_DRIVE, 100);
    mix = (mix_frame_t){0};
    fx_channel(&fx, 0.1f, &mix);
    CHECK(mix.dry[0] > 0.5f && mix.dry[0] < 1);
}

static void test_hold_fx(void)
{
    engine_t e;
    engine_init(&e);
    engine_set_sound(&e, 4, SAMPLER);
    e.rack = fx_create();
    CHECK(e.rack != NULL);
    float *wave = malloc(sizeof(float) * 30000);
    for (int i = 0; i < 30000; i++)
        wave[i] = 0.2f * sinf(i * 0.31f);
    engine_set_sample(&e, 4, wave, 30000);
    engine_trigger(&e, 4);
    static int16_t buf[2 * 14000];
    engine_render(&e, buf, 14000);
    int pos = 14000;
    for (int pad = 0; pad < FX_PAN; pad++) {
        e.held_fx = 1u << pad;
        engine_render(&e, buf, 512);
        int changed = 0;
        for (int i = 300; i < 512; i++)
            if (fabsf(buf[2*i] / 32767.0f - wave[pos+i] * 0.512f) > 0.001f)
                changed++;
        CHECK(changed > 10);
        pos += 512;
        e.held_fx = 0;
        engine_render(&e, buf, 512);
        CHECK(fabsf(buf[1000] / 32767.0f - wave[pos+500] * 0.512f) < 0.0001f);
        pos += 512;
    }
    engine_free(&e);
}

static void test_live(void)
{
    engine_t e;
    static int16_t out[2 * 96001];
    engine_init(&e);
    CHECK(engine_key(&e, 11) == 71);
    e.scale = 2;
    CHECK(engine_key(&e, 2) == 63 && engine_key(&e, 7) == 72);
    e.midi = capture;
    engine_set_sound(&e, 2, MIDI_OUT);
    step_t v = STEP_DEFAULT;
    v.chord = 2;
    events = 0;
    engine_preview(&e, 2, v);
    CHECK(events == 3 && pitch == 67 && status == 0x92);
    engine_note_off(&e, 2);
    CHECK(events == 6 && pitch == 67 && status == 0x82);
    e.solo = 1;
    engine_preview(&e, 2, v);
    CHECK(events == 6);
    e.solo = 0;
    e.temporary = 4;
    engine_preview(&e, 2, v);
    CHECK(events == 6);
    e.temporary = 0;
    engine_set_sound(&e, 3, LEAD);
    engine_preview(&e, 3, v);
    CHECK(e.harmony[3][0].v.f0 > e.tracks[3].v.f0);
    e.fill = 1;
    engine_play(&e);
    engine_render(&e, out, 5400);
    CHECK(e.tracks[0].triggers == 2 && !e.patterns[0].cells[0][0].on);
    int p;
    CHECK(engine_record_position(&e, 3, &v, &p) == 1 && p == 0);
    e.patterns[p].cells[3][1] = v;
    e.quantize = 2;
    CHECK(engine_record_position(&e, 4, &v, &p) == 1 && v.timing == -10);
    e.quantize = 1;
    CHECK(engine_record_position(&e, 5, &v, &p) == 0);
    engine_render(&e, out, 700);
    CHECK(e.tracks[3].triggers == 1);
    e.fill = 0;
    e.mode = 2;
    e.chain_len = 2;
    e.chain[0] = 1;
    e.patterns[1].length = 32;
    engine_play(&e);
    engine_render(&e, out, 96000);
    CHECK(e.current == 1);
    engine_render(&e, out, 95900);
    CHECK(engine_record_position(&e, 6, &v, &p) == 0 && p == 0);
    e.patterns[p].cells[6][0] = v;
    engine_render(&e, out, 101);
    CHECK(e.tracks[6].triggers == 0);
    CHECK(e.current == 0 && e.playing);
    engine_render(&e, out, 96000);
    CHECK(!e.playing);
    e.mode = 1;
    engine_play(&e);
    for (int i = 0; i < 3; i++)
        engine_render(&e, out, 96001);
    CHECK(e.playing && e.current == 1 && e.chain_pos == 0);
    engine_stop(&e);
    engine_init(&e);
    e.midi = capture;
    e.sync = 1;
    events = 0;
    engine_play(&e);
    CHECK(status == 0xfa);
    engine_render(&e, out, 24000);
    CHECK(events == 25 && status == 0xf8);
    engine_stop(&e);
    CHECK(status == 0xfc);
    e.sync = 2;
    engine_realtime(&e, 0xfa);
    for (int i = 0; i < 6; i++) {
        engine_realtime(&e, 0xf8);
        engine_render(&e, out, 1500);
    }
    CHECK(e.step == 0);
    engine_realtime(&e, 0xf8);
    engine_render(&e, out, 1);
    CHECK(e.step == 1);
    engine_realtime(&e, 0xfc);
    CHECK(!e.playing);
    engine_realtime(&e, 0xfb);
    CHECK(e.playing && e.next_index == 2);
}

static unsigned led_color(const uint8_t pixel[3])
{
    return (pixel[0] << 16) | (pixel[1] << 8) | pixel[2];
}

static void test_key_leds(void)
{
    /* Physical RMK indices, including the reversed right half of each row. */
    const int steps[] = {1,2,3,4,5,11,10,9,13,14,15,16,17,23,22,21};
    const int tracks[] = {25,26,27,28,29,35,34,33};
    engine_t e;
    engine_init(&e);
    uint8_t rgb[42][3];
    loop_led_state_t state = {.view = LED_GRID, .track = 5, .bar = 7};
    e.patterns[0].length = 128;
    e.tracks[7].mute = true;
    e.playing = true;
    for (int i = 0; i < 16; i++) {
        e.patterns[0].cells[5][112+i].on = true;
        e.step = 112+i;
        loop_led_frame(&e, state, 0, rgb);
        CHECK(led_color(rgb[steps[i]]) == 0xffffff);
    }
    e.step = 0;
    loop_led_frame(&e, state, 0, rgb);
    for (int i = 0; i < 16; i++)
        CHECK(led_color(rgb[steps[i]]) == 0xff8800);
    for (int t = 0; t < 8; t++)
        CHECK(led_color(rgb[tracks[t]]) == (t == 5 ? 0x00ddff : t == 7 ? 0x880000 : 0x222233));
    e.patterns[0].lengths[5] = 113;
    loop_led_frame(&e, state, 0, rgb);
    CHECK(led_color(rgb[1]) && !led_color(rgb[2]));
    state.view = LED_BANK;
    e.selected = 1;
    e.patterns[2].cells[3][0].on = true;
    loop_led_frame(&e, state, 0, rgb);
    CHECK(led_color(rgb[1]) == 0x00dd66 && led_color(rgb[2]) == 0x00ddff);
    CHECK(led_color(rgb[3]) == 0xff8800 && led_color(rgb[4]) == 0x222233);
    state.view = LED_SONG;
    loop_led_frame(&e, state, 0, rgb);
    CHECK(led_color(rgb[13]) == 0x00dd66 && led_color(rgb[27]) == 0xff8800);
    state.view = LED_KEYS;
    state.recording = true;
    e.scale = 2;
    e.key = 3;
    loop_led_frame(&e, state, 0, rgb);
    CHECK(led_color(rgb[13]) == 0xff8800 && led_color(rgb[17]) == 0xff8800);
    CHECK(led_color(rgb[2]) == 0x00ddff && led_color(rgb[4]) == 0xff0000);
    loop_led_frame(&e, state, 250, rgb);
    CHECK(!led_color(rgb[4]));
    state.recording = false;
    state.view = LED_MIXER;
    e.held_fx = 1u << FX_DELAY;
    loop_led_frame(&e, state, 0, rgb);
    CHECK(led_color(rgb[4]) == 0xffffff && led_color(rgb[5]) == 0x00dd66);
    CHECK(!led_color(rgb[13]));
    state.view = LED_OFF;
    loop_led_frame(&e, state, 0, rgb);
    for (int i = 0; i < 42; i++)
        CHECK(!led_color(rgb[i]));
}

int main(void)
{
    test_key_leds();
    test_live();
    test_fx();
    test_hold_fx();
    test_slices();
    test_capture_and_choke();
    test_rhythm();
    test_locks();
    test_range_edit();
    test_loop();
    test_patterns();
    test_step_detail();
    test_edit();
    test_bank_file();
    test_timing();
    test_swing();
    test_limiter_and_mute();
    test_empty_sample_track();
    test_project_roundtrip();
    test_wav();
    test_trim();
    test_names();
    test_params();
    test_sample_params();
    if (failures) {
        fprintf(stderr, "loop-test: %d failure(s)\n", failures);
        return 1;
    }
    printf("loop-test: ok\n");
    return 0;
}
