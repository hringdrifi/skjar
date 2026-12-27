/*
 * skjar-rogue の音のテスト（ctest で走らせる。音は鳴らさない）。
 *
 * - 効果音がどれも空でなく、長すぎず、音割れせず、始まりと終わりでぷつっと言わないこと
 * - 鳴らした音が、鳴り終わってこだまも消えること。左右の振り分けが効くこと
 * - 全部を一度に重ねても壊れないこと。消音にすると 0 になること
 *
 * 引数に WAV のファイル名を付けると、効果音を順に（最後に、火鉢と溶岩のそばの洞窟の音を）並べて書く。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/sound.h"

static int failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fprintf(stderr, "\n");                          \
            failures++;                                     \
        }                                                   \
    } while (0)

static int16_t block[SND_RATE * 2];     /* 1 秒 */

static int peak(int channel)
{
    int p = 0;
    for (int i = channel; i < SND_RATE * 2; i += 2)
        if (abs(block[i]) > p)
            p = abs(block[i]);
    return p;
}

static void test_waves(void)
{
    for (int id = 0; id < SND_COUNT; id++) {
        int n;
        const int16_t *w = snd_wave((snd_id_t)id, &n);
        CHECK(w != NULL, "sound %d is missing", id);
        if (!w)
            continue;
        int p = 0;
        for (int i = 0; i < n; i++)
            if (abs(w[i]) > p)
                p = abs(w[i]);
        CHECK(n > SND_RATE / 50 && n < SND_RATE * 5 / 2, "sound %d has %d frames", id, n);
        CHECK(p > 2000 && p < 24000, "sound %d peaks at %d", id, p);
        CHECK(abs(w[0]) < 1000 && abs(w[n - 1]) < 50, "sound %d clicks (%d, %d)", id, w[0], w[n - 1]);
    }
}

static void test_mix(void)
{
    snd_ambience(0, 0, 0);
    snd_play(SND_HIT, 1.0f, -1.0f, 1.0f, 0);
    snd_render(block, SND_RATE);
    CHECK(peak(0) > 8000 && peak(0) > peak(1) * 3 / 2, "pan to the left: %d, %d", peak(0), peak(1));
    for (int i = 0; i < 3; i++)
        snd_render(block, SND_RATE);
    CHECK(peak(0) < 8 && peak(1) < 8, "the echo does not die out: %d, %d", peak(0), peak(1));

    snd_play(SND_HIT, 1.0f, 0.0f, 1.0f, 500);
    snd_render(block, SND_RATE);
    int early = 0;
    for (int i = 0; i < SND_RATE * 49 / 100 * 2; i++)
        if (abs(block[i]) > early)
            early = abs(block[i]);
    CHECK(early < 8 && peak(0) > 8000, "delay: %d before, %d in all", early, peak(0));

    for (int k = 0; k < 3; k++)
        for (int id = 0; id < SND_COUNT; id++)
            snd_play((snd_id_t)id, 1.0f, 0.0f, 1.0f, 0);
    snd_ambience(1, 1, 1);
    snd_render(block, SND_RATE);
    CHECK(peak(0) > 8000, "nothing plays when many sounds overlap: %d", peak(0));

    snd_set_on(false);
    for (int i = 0; i < 2; i++)
        snd_render(block, SND_RATE);
    CHECK(peak(0) == 0 && peak(1) == 0, "not silent when off: %d, %d", peak(0), peak(1));
    snd_set_on(true);
    for (int i = 0; i < 5; i++)
        snd_render(block, SND_RATE);
}

static void put_le(unsigned char *p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

static int write_wav(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    enum { AMB = 12 };
    int seconds = 0;
    unsigned char head[44] = { 0 };
    fwrite(head, 1, sizeof head, f);
    snd_ambience(0, 0, 0);
    for (int i = 0; i < 6; i++)
        snd_render(block, SND_RATE);
    for (int id = 0; id < SND_COUNT; id++) {
        int n;
        snd_wave((snd_id_t)id, &n);
        printf("%3d s  sound %d\n", seconds, id);
        snd_play((snd_id_t)id, 1.0f, 0.0f, 1.0f, 0);
        for (int s = 0; s < n / SND_RATE + 1; s++, seconds++) {
            snd_render(block, SND_RATE);
            fwrite(block, 4, SND_RATE, f);
        }
    }
    printf("%3d s  ambience: wind\n%3d s  + brazier\n%3d s  + lava\n", seconds, seconds + AMB, seconds + AMB * 2);
    for (int s = 0; s < AMB * 3; s++, seconds++) {
        snd_ambience(1, s >= AMB && s < AMB * 2 ? 1 : 0, s >= AMB * 2 ? 1 : 0);
        snd_render(block, SND_RATE);
        fwrite(block, 4, SND_RATE, f);
    }
    uint32_t bytes = (uint32_t)seconds * SND_RATE * 4;
    memcpy(head, "RIFF", 4);
    put_le(head + 4, 36 + bytes, 4);
    memcpy(head + 8, "WAVEfmt ", 8);
    put_le(head + 16, 16, 4);
    put_le(head + 20, 1, 2);
    put_le(head + 22, 2, 2);
    put_le(head + 24, SND_RATE, 4);
    put_le(head + 28, SND_RATE * 4, 4);
    put_le(head + 32, 4, 2);
    put_le(head + 34, 16, 2);
    memcpy(head + 36, "data", 4);
    put_le(head + 40, bytes, 4);
    fseek(f, 0, SEEK_SET);
    fwrite(head, 1, sizeof head, f);
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    snd_prepare();
    if (argc > 1)
        return write_wav(argv[1]);
    /* 音量は 0 から 1 へなめらかに上がるので、先に少し進める */
    snd_render(block, SND_RATE);
    test_waves();
    test_mix();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("rogue sound tests passed\n");
    return 0;
}
