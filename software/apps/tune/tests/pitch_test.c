/* pitch.c のテスト：作った音（正弦波・倍音の多い音）の高さを 1 回で 1 セント以内、雑音入り（SN 比 15 dB くらい）を
 * 2 セント以内で測れるか（アプリは 3 回の中央値と針の動きでさらにならす）、
 * 小さい音と雑音を音にしないか、音名とセントの計算が合っているか */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/pitch.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum { SINE, RICH, NOISY };

/* 48 kHz で 0.2 秒の音を作って渡し、測る */
static pitch_result_t measure(double hz, int kind, double amp)
{
    static pitch_t p;
    pitch_init(&p);
    unsigned seed = 1;
    int16_t s[9600];
    for (int i = 0; i < 9600; i++) {
        double t = (double)i / PITCH_IN_RATE, v = 0.0;
        if (kind == SINE) {
            v = sin(2 * M_PI * hz * t);
        } else {
            /* 弦に似た音：基音より 2 倍音のほうが強い（オクターブを間違えやすい音） */
            static const double h[] = { 0.6, 1.0, 0.5, 0.35, 0.25, 0.15, 0.1, 0.05 };
            for (int k = 0; k < 8; k++)
                v += h[k] * sin(2 * M_PI * hz * (k + 1) * t + k);
            v /= 2.0;
        }
        if (kind == NOISY) {
            seed = seed * 1103515245u + 12345u;
            v += 0.15 * (((seed >> 16) & 0x7FFF) / 16384.0 - 1.0);
        }
        s[i] = (int16_t)(v * amp * 32767.0);
    }
    pitch_push(&p, s, 9600);
    return pitch_estimate(&p, -54.0);
}

static void check_pitch(double hz, int kind)
{
    pitch_result_t r = measure(hz, kind, 0.4);
    double cents = r.voiced ? 1200.0 * log2(r.hz / hz) : 9999.0;
    double limit = kind == NOISY ? 2.0 : 1.0;
    CHECK(r.voiced && fabs(cents) < limit, "%.2f Hz (kind %d): got %s %.3f Hz (%+.2f cents, clarity %.2f)",
          hz, kind, r.voiced ? "voiced" : "unvoiced", r.hz, cents, r.clarity);
}

int main(void)
{
    /* ギター・ベースの開放弦、A4、高い音、半端な高さ */
    const double freqs[] = { 41.20, 55.0, 73.42, 82.41, 110.0, 146.83, 196.0, 246.94, 329.63,
                             440.0, 466.16, 880.0, 1046.5, 1760.0, 123.4, 287.7 };
    for (unsigned i = 0; i < sizeof freqs / sizeof freqs[0]; i++) {
        check_pitch(freqs[i], SINE);
        check_pitch(freqs[i], RICH);
        check_pitch(freqs[i], NOISY);
    }

    /* 小さい音（−70 dBFS くらい）は測らない */
    pitch_result_t quiet = measure(440.0, SINE, 0.0004);
    CHECK(!quiet.voiced, "quiet tone should be unvoiced (level %.1f dB)", quiet.level_db);
    CHECK(quiet.level_db < -60.0 && quiet.level_db > -80.0, "quiet level %.1f dB", quiet.level_db);

    /* 雑音だけ：音にしない */
    {
        static pitch_t p;
        pitch_init(&p);
        int16_t s[9600];
        unsigned seed = 7;
        for (int i = 0; i < 9600; i++) {
            seed = seed * 1103515245u + 12345u;
            s[i] = (int16_t)((int)((seed >> 16) & 0x7FFF) - 16384);
        }
        pitch_push(&p, s, 9600);
        pitch_result_t r = pitch_estimate(&p, -54.0);
        CHECK(!r.voiced, "white noise should be unvoiced (got %.1f Hz, clarity %.2f)", r.hz, r.clarity);
    }

    /* 音名とセント */
    note_t n = note_from_hz(440.0, 440.0);
    CHECK(n.midi == 69 && n.letter == 'A' && !n.sharp && n.octave == 4 && fabs(n.cents) < 1e-9, "A4");
    n = note_from_hz(261.6256, 440.0);
    CHECK(n.midi == 60 && n.letter == 'C' && n.octave == 4 && fabs(n.cents) < 0.01, "C4 %c%d %.3f", n.letter, n.octave, n.cents);
    n = note_from_hz(277.1826, 440.0);
    CHECK(n.letter == 'C' && n.sharp && n.octave == 4, "C#4");
    n = note_from_hz(246.9417, 440.0);
    CHECK(n.letter == 'B' && n.octave == 3, "B3 %c%d", n.letter, n.octave);
    n = note_from_hz(442.0, 440.0);
    CHECK(n.midi == 69 && fabs(n.cents - 7.85) < 0.01, "442 Hz = A4 +7.85 (got %.2f)", n.cents);
    n = note_from_hz(442.0, 442.0);
    CHECK(n.midi == 69 && fabs(n.cents) < 1e-9, "A4 at 442");
    n = note_from_hz(41.2034, 440.0);
    CHECK(n.letter == 'E' && n.octave == 1, "E1");
    CHECK(fabs(note_hz(57, 440.0) - 220.0) < 1e-9, "note_hz A3");

    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("pitch: all ok\n");
    return 0;
}
