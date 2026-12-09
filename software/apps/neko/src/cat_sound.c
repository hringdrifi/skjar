#include "cat_sound.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#define GETPID() _getpid()
#else
#include <unistd.h>
#define GETPID() getpid()
#endif


static char meow_paths[CAT_MEOW_COUNT][512];
static char hiss_path[512];
static bool ready;

#include "cat_recordings.inc"

bool cat_sound_write(const char *path, const char *kind)
{
    for (size_t i = 0; i < sizeof recordings / sizeof recordings[0]; i++) {
        if (strcmp(kind, recordings[i].name) != 0)
            continue;
        FILE *file = fopen(path, "wb");
        if (!file)
            return false;
        bool ok = fwrite(recordings[i].data, 1, recordings[i].size, file) == recordings[i].size;
        return fclose(file) == 0 && ok;
    }
    return false;
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

uint32_t cat_sound_ms(const char *kind)
{
    for (size_t i = 0; i < sizeof recordings / sizeof recordings[0]; i++) {
        if (strcmp(kind, recordings[i].name) != 0)
            continue;
        /* RIFF の見出し：28 バイト目から 1 秒のバイト数。そのあとの "data" の大きさ */
        const unsigned char *d = recordings[i].data;
        size_t n = recordings[i].size;
        if (n < 44)
            return 0;
        uint32_t bytes_per_s = le32(d + 28);
        for (size_t at = 12; at + 8 <= n && bytes_per_s;) {
            uint32_t len = le32(d + at + 4);
            if (memcmp(d + at, "data", 4) == 0)
                return (uint32_t)((uint64_t)len * 1000u / bytes_per_s);
            at += 8 + len + (len & 1);
        }
        return 0;
    }
    return 0;
}

static void temp_dir(char *out, size_t size)
{
#if defined(_WIN32)
    DWORD n = GetTempPathA((DWORD)size, out);
    if (n == 0 || n >= size)
        snprintf(out, size, ".\\");
#else
    const char *d = getenv("TMPDIR");
    snprintf(out, size, "%s/", d && *d ? d : "/tmp");
#endif
}

bool cat_sound_init(void)
{
    char dir[400];
    temp_dir(dir, sizeof dir);
    int pid = (int)GETPID();
    ready = true;
    for (int v = 0; v < CAT_MEOW_COUNT && ready; v++) {
        char kind[8];
        snprintf(kind, sizeof kind, "meow%d", v);
        snprintf(meow_paths[v], sizeof meow_paths[v], "%sskjar-neko-%d-%s.wav", dir, pid, kind);
        ready = cat_sound_write(meow_paths[v], kind);
    }
    snprintf(hiss_path, sizeof hiss_path, "%sskjar-neko-%d-hiss.wav", dir, pid);
    if (ready)
        ready = cat_sound_write(hiss_path, "hiss");
    if (!ready) {
        fprintf(stderr, "neko: cannot write the sounds in %s, running silent\n", dir);
        cat_sound_cleanup();
    }
    return ready;
}

void cat_sound_meow(int variant)
{
    if (ready && variant >= 0 && variant < CAT_MEOW_COUNT)
        platform_audio_play(meow_paths[variant]);
}

void cat_sound_hiss(void)
{
    if (ready)
        platform_audio_play(hiss_path);
}

void cat_sound_cleanup(void)
{
    platform_audio_stop();
    for (int v = 0; v < CAT_MEOW_COUNT; v++) {
        if (meow_paths[v][0])
            remove(meow_paths[v]);
    }
    if (hiss_path[0])
        remove(hiss_path);
    ready = false;
}
