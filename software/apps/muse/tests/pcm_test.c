/* 声の加工のテスト：16 kHz に落ちるか、音量がそろうか、高すぎる音と直流が消えるか */
#include "../src/pcm.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); return 1; } } while (0)

static bool feed(double hz, double size, double dc, int ms)
{
    int16_t buf[480];
    static int t;
    bool room = true;
    for (int k = 0; k < ms / 10; k++) {
        for (int i = 0; i < 480; i++, t++)
            buf[i] = (int16_t)lrint(dc + size * sin(2 * 3.14159265358979 * hz * t / 48000.0));
        room = pcm_feed(buf, 480);
    }
    return room;
}

/* 後ろ半分の、hz の成分の大きさ */
static double part(double hz)
{
    const int16_t *s = pcm_samples();
    int n = pcm_count(), from = n / 2;
    double re = 0, im = 0;
    for (int i = from; i < n; i++) {
        re += s[i] * cos(2 * 3.14159265358979 * hz * i / 16000.0);
        im += s[i] * sin(2 * 3.14159265358979 * hz * i / 16000.0);
    }
    return 2 * sqrt(re * re + im * im) / (n - from);
}

int main(void)
{
    char out[16];
    CHECK(pcm_base64("abcd", 4, out) == 8 && strcmp(out, "YWJjZA==") == 0);
    CHECK(pcm_base64("\xff\xfe\xfd", 3, out) == 4 && strcmp(out, "//79") == 0);

    /* 小さい声（約 −60 dBFS）と、マイクの直流 */
    CHECK(pcm_begin());
    CHECK(feed(1000, 45, 300, 1000));
    CHECK(pcm_count() == 16000);
    CHECK(pcm_level() > 0.1f && pcm_level() < 0.6f);
    CHECK(pcm_finish());
    CHECK(part(1000) > 5000 && part(1000) < 12000);
    double sum = 0;
    for (int i = 8000; i < 16000; i++)
        sum += pcm_samples()[i];
    CHECK(fabs(sum / 8000) < 100);

    /* 12 kHz は、16 kHz に落とすと 4 kHz に化けるので、先に消えていること */
    CHECK(pcm_begin());
    feed(1000, 1000, 0, 500);
    feed(12000, 1000, 0, 500);
    CHECK(pcm_finish());
    CHECK(part(4000) < 30);

    /* 大きい声は、上げずにそのまま */
    CHECK(pcm_begin());
    feed(500, 20000, 0, 500);
    CHECK(pcm_finish());
    CHECK(fabs(part(500) - 20000) < 400);

    /* 黙っているマイク */
    CHECK(pcm_begin());
    feed(1000, 0, 200, 500);
    CHECK(!pcm_finish());

    /* 60 秒で止まる */
    CHECK(pcm_begin());
    CHECK(!feed(300, 1000, 0, 61000));
    CHECK(pcm_count() == PCM_RATE * PCM_SECONDS_MAX);
    pcm_free();
    printf("pcm: ok\n");
    return 0;
}
