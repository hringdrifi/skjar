/* music.c（CM0 で鳴らす音楽の、曲の並びと状態）のテスト。鳴らす側（music_player.h）は、ここのにせもの */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/music.h"
#include "../src/music_player.h"

static int failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

/* ---- にせものの music_player ---- */

static const char *const *fake_files;   /* player_scan が返す並び（NULL で終わる） */
static uint32_t now_ms;
static bool running, paused, fail_start;
static char playing[256];
static int starts, stops, last_volume = -1;
static char last_mixer[48];

int player_scan(const char *dir, char ***paths)
{
    (void)dir;
    int n = 0;
    while (fake_files && fake_files[n])
        n++;
    *paths = n ? malloc((size_t)n * sizeof **paths) : NULL;
    for (int i = 0; i < n; i++) {
        (*paths)[i] = malloc(strlen(fake_files[i]) + 1);
        strcpy((*paths)[i], fake_files[i]);
    }
    return n;
}

bool player_start(const char *path, int volume)
{
    (void)volume;
    starts++;
    snprintf(playing, sizeof playing, "%s", path);
    running = !fail_start;
    paused = false;
    return true;    /* 動かせても、すぐ終わることがある（ffmpeg が読めないファイル） */
}

void player_pause(bool p)
{
    paused = p;
}

void player_stop(void)
{
    stops++;
    running = false;
}

bool player_running(void)
{
    return running;
}

void player_set_volume(const char *mixer, int volume)
{
    snprintf(last_mixer, sizeof last_mixer, "%s", mixer);
    last_volume = volume;
}

uint32_t player_now_ms(void)
{
    return now_ms;
}

/* ---- テスト ---- */

static void test_file_names(void)
{
    CHECK(music_is_audio_file("a.mp3"));
    CHECK(music_is_audio_file("A.MP3"));
    CHECK(music_is_audio_file("song.Flac"));
    CHECK(music_is_audio_file("x.y.opus"));
    CHECK(!music_is_audio_file("cover.jpg"));
    CHECK(!music_is_audio_file("mp3"));
    CHECK(!music_is_audio_file(".mp3"));
    CHECK(!music_is_audio_file("a.mp3x"));
    CHECK(!music_is_audio_file("a.mp"));
}

static void test_empty(void)
{
    fake_files = NULL;
    music_init("/music", "DAC", 60);
    CHECK(music_rescan() == 0);
    CHECK(music_index() == -1);
    CHECK(strcmp(music_title(), "") == 0);
    starts = 0;
    music_play_pause();
    music_next();
    music_prev();
    CHECK(starts == 0);
    CHECK(music_state() == MUSIC_STOPPED);
    CHECK(!music_poll());
}

static void test_play(void)
{
    /* パスの順に並ぶ（大文字と小文字は区別しない）。曲名はファイル名から拡張子を除いたもの */
    static const char *const files[] = { "/music/b/Two.flac", "/music/C three.ogg", "/music/a one.mp3", NULL };
    fake_files = files;
    now_ms = 1000;
    music_init("/music", "DAC", 60);
    CHECK(music_rescan() == 3);
    CHECK(music_index() == 0);
    CHECK(strcmp(music_title(), "a one") == 0);
    CHECK(strcmp(music_dir(), "/music") == 0);

    starts = 0;
    music_play_pause();
    CHECK(music_state() == MUSIC_PLAYING);
    CHECK(starts == 1 && strcmp(playing, "/music/a one.mp3") == 0);
    CHECK(last_volume == 60 && strcmp(last_mixer, "DAC") == 0);

    /* 一時停止の間は、鳴らした時間が進まない */
    now_ms += 2000;
    CHECK(music_elapsed_ms() == 2000);
    music_play_pause();
    CHECK(music_state() == MUSIC_PAUSED && paused);
    now_ms += 5000;
    CHECK(music_elapsed_ms() == 2000);
    CHECK(!music_poll());
    music_play_pause();
    CHECK(music_state() == MUSIC_PLAYING && !paused);
    now_ms += 500;
    CHECK(music_elapsed_ms() == 2500);

    /* ⏮：3 秒までは前の曲（最初の曲の前は最後の曲）、それより先なら同じ曲の頭から */
    music_prev();
    CHECK(music_index() == 2 && strcmp(music_title(), "C three") == 0);
    CHECK(music_elapsed_ms() == 0);
    now_ms += 4000;
    music_prev();
    CHECK(music_index() == 2 && music_elapsed_ms() == 0 && starts == 3);

    /* ⏭：最後の曲の次は最初の曲 */
    music_next();
    CHECK(music_index() == 0);
    music_next();
    CHECK(music_index() == 1 && strcmp(playing, "/music/b/Two.flac") == 0);

    /* 曲が終わったら、次の曲へ */
    now_ms += 180000;
    running = false;
    CHECK(music_poll());
    CHECK(music_index() == 2 && music_state() == MUSIC_PLAYING && running);
    CHECK(!music_poll());

    /* 止めると、次は同じ曲の頭から。止まっている間は、曲が終わっても進まない */
    music_stop();
    CHECK(music_state() == MUSIC_STOPPED && !running && music_elapsed_ms() == 0);
    CHECK(!music_poll());
    music_play_pause();
    CHECK(music_index() == 2 && music_state() == MUSIC_PLAYING);
    music_stop();
}

static void test_volume(void)
{
    static const char *const files[] = { "/music/a.mp3", NULL };
    fake_files = files;
    music_init("/music", "DAC", 95);
    music_rescan();
    music_volume_step(MUSIC_VOLUME_STEP);
    CHECK(music_volume() == 100 && last_volume == 100);
    music_volume_step(MUSIC_VOLUME_STEP);
    CHECK(music_volume() == 100);
    music_mute_toggle();
    CHECK(music_muted() && last_volume == 0 && music_volume() == 100);
    music_mute_toggle();
    CHECK(!music_muted() && last_volume == 100);
    /* 消音の間に音量を変えると、消音は解ける */
    music_mute_toggle();
    music_volume_step(-MUSIC_VOLUME_STEP);
    CHECK(!music_muted() && last_volume == 95);
    /* スライダー：値をそのまま決める。範囲の外は端に寄せ、消音は解ける */
    music_set_volume(42);
    CHECK(music_volume() == 42 && last_volume == 42);
    music_mute_toggle();
    music_set_volume(130);
    CHECK(!music_muted() && music_volume() == 100 && last_volume == 100);
    music_set_volume(-5);
    CHECK(music_volume() == 0 && last_volume == 0);
    music_set_volume(95);
    for (int i = 0; i < 30; i++)
        music_volume_step(-MUSIC_VOLUME_STEP);
    CHECK(music_volume() == 0 && last_volume == 0);
}

/* どの曲も鳴らせない（すぐ終わる）ときは、1 周したところで止まる（回り続けない） */
static void test_unplayable(void)
{
    static const char *const files[] = { "/music/a.mp3", "/music/b.mp3", "/music/c.mp3", NULL };
    fake_files = files;
    music_init("/music", "DAC", 60);
    music_rescan();
    fail_start = true;
    starts = 0;
    music_play_pause();
    int polls = 0;
    while (music_state() == MUSIC_PLAYING && polls < 100) {
        now_ms += 200;
        music_poll();
        polls++;
    }
    CHECK(music_state() == MUSIC_STOPPED);
    CHECK(starts == 3);
    fail_start = false;

    /* 1 曲だけ鳴らせないなら、飛ばして続ける */
    starts = 0;
    music_play_pause();
    CHECK(running);
    now_ms += 60000;
    running = false;
    fail_start = true;
    CHECK(music_poll());        /* 次の曲は、すぐ終わる */
    fail_start = false;
    now_ms += 200;
    CHECK(music_poll());
    CHECK(music_state() == MUSIC_PLAYING && running);
    music_shutdown();
    CHECK(music_count() == 0 && music_index() == -1);
}

int main(void)
{
    test_file_names();
    test_empty();
    test_play();
    test_volume();
    test_unplayable();
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("music: ok\n");
    return 0;
}
