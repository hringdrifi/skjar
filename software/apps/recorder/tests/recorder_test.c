/* skjar-recorder の中身のテスト：.wav の読み書き、途中で落ちたファイル、一覧と名前、ゲインと直流取り */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/clips.h"
#include "../src/level.h"
#include "../src/wav.h"

#if defined(_WIN32)
#include <direct.h>
#define RMDIR(p) _rmdir(p)
#else
#include <unistd.h>
#define RMDIR(p) rmdir(p)
#endif

static int failures;

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                         \
        }                                                                       \
    } while (0)

static char dir[600];

static void make_test_dir(void)
{
    const char *tmp = getenv("TEMP");
    if (!tmp)
        tmp = getenv("TMPDIR");
    if (!tmp)
        tmp = "/tmp";
    snprintf(dir, sizeof dir, "%s/skjar-recorder-test-%ld", tmp, (long)time(NULL));
    CHECK(clips_make_dir(dir));
    CHECK(clips_make_dir(dir));                 /* もうあっても true */
}

static void write_wav(const char *name, int samples, int16_t value)
{
    char path[800];
    clips_path(dir, name, path, sizeof path);
    wav_writer_t w;
    CHECK(wav_open(&w, path, 48000));
    int16_t buf[1000];
    for (int i = 0; i < 1000; i++)
        buf[i] = (int16_t)(i % 2 ? value : -value);
    for (int done = 0; done < samples; done += 1000)
        CHECK(wav_write(&w, buf, samples - done < 1000 ? samples - done : 1000));
    CHECK(wav_close(&w));
}

static void test_wav(void)
{
    write_wav("a.wav", 72000, 1000);            /* 1.5 秒 */
    char path[800];
    clips_path(dir, "a.wav", path, sizeof path);
    wav_info_t info;
    CHECK(wav_read_info(path, &info));
    CHECK(info.rate == 48000 && info.channels == 1 && info.bits == 16);
    CHECK(info.data_offset == 44);
    CHECK(info.frames == 72000);
    CHECK(wav_duration_ms(path) == 1500);

    uint16_t peaks[10];
    CHECK(wav_overview(path, 10, peaks));
    for (int i = 0; i < 10; i++)
        CHECK(peaks[i] == 1000);

    /* 書いている途中で落ちた：頭の大きさが古いまま（1 秒ごとにしか書き直さない）でも、ファイルの残りを数える */
    wav_writer_t w;
    clips_path(dir, "crash.wav", path, sizeof path);
    CHECK(wav_open(&w, path, 48000));
    int16_t buf[48000];
    memset(buf, 0, sizeof buf);
    CHECK(wav_write(&w, buf, 48000));           /* ここで頭を書き直す（1 秒分） */
    CHECK(wav_write(&w, buf, 24000));
    fclose(w.f);                                /* wav_close を呼ばずに閉じる */
    CHECK(wav_duration_ms(path) == 1500);

    /* .wav でないもの */
    clips_path(dir, "bad.wav", path, sizeof path);
    FILE *f = fopen(path, "wb");
    fputs("not a wave file at all", f);
    fclose(f);
    CHECK(wav_duration_ms(path) == -1);
    clips_path(dir, "missing.wav", path, sizeof path);
    CHECK(wav_duration_ms(path) == -1);
}

static void test_clips(void)
{
    clip_t c[CLIPS_MAX];
    int n = clips_list(dir, c, CLIPS_MAX);
    CHECK(n == 3);                              /* a.wav、crash.wav、bad.wav */

    char name[CLIPS_NAME_MAX];
    struct tm tm = { 0 };
    tm.tm_year = 2026 - 1900;
    tm.tm_mon = 11;
    tm.tm_mday = 9;
    tm.tm_hour = 14;
    tm.tm_min = 3;
    tm.tm_sec = 22;
    tm.tm_isdst = -1;
    time_t t = mktime(&tm);
    CHECK(clips_new_name(dir, t, name, sizeof name));
    CHECK(strcmp(name, "rec-20261209-140322.wav") == 0);
    write_wav(name, 4800, 10);
    CHECK(clips_new_name(dir, t, name, sizeof name));
    CHECK(strcmp(name, "rec-20261209-140322-2.wav") == 0);
    write_wav(name, 4800, 10);

    n = clips_list(dir, c, CLIPS_MAX);
    CHECK(n == 5);
    bool found = false;
    for (int i = 0; i < n; i++)
        if (strcmp(c[i].name, "rec-20261209-140322-2.wav") == 0) {
            found = true;
            CHECK(c[i].duration_ms == 100);
        }
    CHECK(found);
    for (int i = 1; i < n; i++)
        CHECK(c[i - 1].mtime >= c[i].mtime);    /* 新しい順 */

    char title[64];
    clips_title("rec-20261209-140322.wav", title, sizeof title);
    CHECK(strcmp(title, "2026-12-09  14:03:22") == 0);
    clips_title("rec-20261209-140322-2.wav", title, sizeof title);
    CHECK(strcmp(title, "2026-12-09  14:03:22 (2)") == 0);
    clips_title("interview.wav", title, sizeof title);
    CHECK(strcmp(title, "interview") == 0);
    clips_title("rec-2026.wav", title, sizeof title);
    CHECK(strcmp(title, "rec-2026") == 0);

    char s[32];
    clips_format_time(0, true, s, sizeof s);
    CHECK(strcmp(s, "0:00.0") == 0);
    clips_format_time(83456, true, s, sizeof s);
    CHECK(strcmp(s, "1:23.4") == 0);
    clips_format_time(3723000, false, s, sizeof s);
    CHECK(strcmp(s, "1:02:03") == 0);
    clips_format_time(-1, false, s, sizeof s);
    CHECK(strcmp(s, "--:--") == 0);

    /* 片付け（消すのも確かめる） */
    n = clips_list(dir, c, CLIPS_MAX);
    for (int i = 0; i < n; i++)
        CHECK(clips_delete(dir, c[i].name));
    CHECK(clips_list(dir, c, CLIPS_MAX) == 0);
    CHECK(!clips_delete(dir, "a.wav"));
    RMDIR(dir);
}

static void test_level(void)
{
    level_t l;
    level_init(&l, 24);
    CHECK(l.gain_db == 24);
    level_set_gain(&l, 20);
    CHECK(l.gain_db == 24);                     /* いちばん近いもの */
    level_set_gain(&l, 5);
    CHECK(l.gain_db == 0);
    CHECK(level_next_gain(0) == 12);
    CHECK(level_next_gain(36) == 0);
    CHECK(level_next_gain(7) == LEVEL_GAIN_DEFAULT);

    /* 直流（+3000）だけなら、しばらくで 0 に近づく */
    level_init(&l, 0);
    int16_t buf[48000];
    for (int i = 0; i < 48000; i++)
        buf[i] = 3000;
    level_process(&l, buf, 48000);
    CHECK(abs(buf[47999]) < 10);

    /* 1 kHz、−40 dBFS に +24 dB → およそ −16 dBFS */
    level_init(&l, 24);
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < 48000; i++)
            buf[i] = (int16_t)lrint(327.67 * sin(2.0 * 3.14159265358979 * 1000.0 * i / 48000.0));
        int peak = level_process(&l, buf, 48000);
        if (k == 1)
            CHECK(fabs(level_dbfs(peak) - (-16.0)) < 0.5);
    }

    /* あふれる分は切る */
    level_init(&l, 36);
    for (int i = 0; i < 4800; i++)
        buf[i] = (int16_t)(i % 2 ? 20000 : -20000);
    int peak = level_process(&l, buf, 4800);
    CHECK(peak == 32767);
    CHECK(level_dbfs(32767) > -0.01);
    CHECK(level_dbfs(0) == -120.0);
}

int main(void)
{
    make_test_dir();
    test_wav();
    test_clips();
    test_level();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("recorder tests passed\n");
    return 0;
}
