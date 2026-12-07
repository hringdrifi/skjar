#include "music.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "music_player.h"

#define RESTART_AFTER_MS 3000   /* ⏮：これより先まで鳴らしていたら、前の曲ではなく同じ曲の頭から */
#define SHORT_PLAY_MS 500       /* これより早く終わった曲は、鳴らせなかったものとみなす */

static char dir[512];
static char mixer[48];
static char **tracks;           /* パスの順 */
static int count;
static int current = -1;
static music_state_t state;
static int volume = 60;
static bool muted;
static uint32_t started_ms;     /* いまの曲を鳴らし始めた（続きを鳴らし始めた）時刻 */
static uint32_t played_ms;      /* その前までに鳴らした時間（一時停止の前のぶん） */
static int short_plays;         /* 続けて、すぐ終わった曲の数（どの曲も鳴らせないときに、回り続けない） */
static char title[256];

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

bool music_is_audio_file(const char *name)
{
    static const char *const exts[] = { "mp3", "flac", "m4a", "aac", "ogg", "opus", "wav", "wma" };
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name)
        return false;
    for (size_t i = 0; i < sizeof exts / sizeof exts[0]; i++) {
        const char *a = dot + 1, *b = exts[i];
        while (*a && *b && lower((unsigned char)*a) == *b)
            a++, b++;
        if (!*a && !*b)
            return true;
    }
    return false;
}

/* パスの順（英字の大文字と小文字は区別しない。同じなら、そのままのバイトの順） */
static int compare_paths(const void *pa, const void *pb)
{
    const unsigned char *a = *(const unsigned char *const *)pa, *b = *(const unsigned char *const *)pb;
    for (size_t i = 0;; i++) {
        int ca = lower(a[i]), cb = lower(b[i]);
        if (ca != cb)
            return ca - cb;
        if (!ca)
            break;
    }
    return strcmp((const char *)a, (const char *)b);
}

static void free_tracks(void)
{
    for (int i = 0; i < count; i++)
        free(tracks[i]);
    free(tracks);
    tracks = NULL;
    count = 0;
    current = -1;
}

static void update_title(void)
{
    title[0] = '\0';
    if (current < 0)
        return;
    const char *path = tracks[current], *name = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            name = p + 1;
    snprintf(title, sizeof title, "%s", name);
    char *dot = strrchr(title, '.');
    if (dot && dot != title)
        *dot = '\0';
}

static void apply_volume(void)
{
    player_set_volume(mixer, muted ? 0 : volume);
}

void music_init(const char *music_dir_path, const char *mixer_name, int vol)
{
    snprintf(dir, sizeof dir, "%s", music_dir_path ? music_dir_path : "");
    snprintf(mixer, sizeof mixer, "%s", mixer_name ? mixer_name : "");
    volume = vol < 0 ? 0 : vol > 100 ? 100 : vol;
    muted = false;
}

int music_rescan(void)
{
    music_stop();
    free_tracks();
    int n = dir[0] ? player_scan(dir, &tracks) : 0;
    if (n <= 0) {
        tracks = NULL;
        n = 0;
    }
    count = n;
    if (count > 0) {
        qsort(tracks, (size_t)count, sizeof tracks[0], compare_paths);
        current = 0;
    }
    update_title();
    fprintf(stderr, "music: %d tracks in %s\n", count, dir);
    return count;
}

void music_shutdown(void)
{
    music_stop();
    free_tracks();
    update_title();
}

static bool have_tracks(void)
{
    return count > 0 || music_rescan() > 0;
}

static void start_current(void)
{
    update_title();
    played_ms = 0;
    started_ms = player_now_ms();
    apply_volume();
    if (player_start(tracks[current], muted ? 0 : volume)) {
        state = MUSIC_PLAYING;
    } else {
        fprintf(stderr, "music: cannot play %s (ffmpeg is needed on PATH)\n", tracks[current]);
        state = MUSIC_STOPPED;
    }
}

void music_play_pause(void)
{
    if (state == MUSIC_PLAYING) {
        played_ms = music_elapsed_ms();
        player_pause(true);
        state = MUSIC_PAUSED;
    } else if (state == MUSIC_PAUSED) {
        started_ms = player_now_ms();
        player_pause(false);
        state = MUSIC_PLAYING;
    } else if (have_tracks()) {
        short_plays = 0;
        start_current();
    }
}

void music_stop(void)
{
    if (state != MUSIC_STOPPED)
        player_stop();
    state = MUSIC_STOPPED;
    played_ms = 0;
}

static void step(int by)
{
    if (!have_tracks())
        return;
    current = (current + by + count) % count;
    short_plays = 0;
    start_current();
}

void music_next(void)
{
    step(1);
}

void music_prev(void)
{
    step(state != MUSIC_STOPPED && music_elapsed_ms() > RESTART_AFTER_MS ? 0 : -1);
}

void music_set_volume(int v)
{
    volume = v < 0 ? 0 : v > 100 ? 100 : v;
    muted = false;
    apply_volume();
}

void music_volume_step(int delta)
{
    music_set_volume(volume + delta);
}

void music_mute_toggle(void)
{
    muted = !muted;
    apply_volume();
}

bool music_poll(void)
{
    if (state != MUSIC_PLAYING || player_running())
        return false;
    /* 曲が終わった：次の曲へ（最後の曲のあとは最初へ）。どの曲もすぐ終わるなら、1 周したところで止める */
    short_plays = music_elapsed_ms() < SHORT_PLAY_MS ? short_plays + 1 : 0;
    if (short_plays >= count) {
        fprintf(stderr, "music: no track could be played\n");
        music_stop();
        return true;
    }
    current = (current + 1) % count;
    start_current();
    return true;
}

music_state_t music_state(void)
{
    return state;
}

int music_count(void)
{
    return count;
}

int music_index(void)
{
    return current;
}

const char *music_title(void)
{
    return title;
}

uint32_t music_elapsed_ms(void)
{
    if (state == MUSIC_PLAYING)
        return played_ms + (player_now_ms() - started_ms);
    return played_ms;
}

int music_volume(void)
{
    return volume;
}

bool music_muted(void)
{
    return muted;
}

const char *music_dir(void)
{
    return dir;
}
