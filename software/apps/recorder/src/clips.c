#include "clips.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wav.h"

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#define SEP "\\"
#else
#include <dirent.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#define SEP "/"
#endif

const char *clips_default_dir(void)
{
    static char dir[600];
#if defined(_WIN32)
    const char *home = getenv("USERPROFILE");
#else
    const char *home = getenv("HOME");
    if (!home || !*home) {
        struct passwd *pw = getpwuid(getuid());
        home = pw ? pw->pw_dir : NULL;
    }
#endif
    snprintf(dir, sizeof dir, "%s" SEP "Recordings", home && *home ? home : ".");
    return dir;
}

bool clips_make_dir(const char *dir)
{
    struct stat st;
    if (stat(dir, &st) == 0)
        return (st.st_mode & S_IFMT) == S_IFDIR;
#if defined(_WIN32)
    return _mkdir(dir) == 0;
#else
    return mkdir(dir, 0755) == 0;
#endif
}

void clips_path(const char *dir, const char *name, char *out, size_t size)
{
    snprintf(out, size, "%s" SEP "%s", dir, name);
}

static bool is_wav(const char *name)
{
    size_t n = strlen(name);
    if (n < 5 || n >= CLIPS_NAME_MAX || name[0] == '.')
        return false;
    const char *e = name + n - 4;
    return e[0] == '.' && (e[1] == 'w' || e[1] == 'W') && (e[2] == 'a' || e[2] == 'A') && (e[3] == 'v' || e[3] == 'V');
}

static int compare_clips(const void *pa, const void *pb)
{
    const clip_t *a = pa;
    const clip_t *b = pb;
    if (a->mtime != b->mtime)
        return a->mtime > b->mtime ? -1 : 1;
    return -strcmp(a->name, b->name);       /* 同じ時刻なら、名前の後ろのほう（-2 など）を先に */
}

static void add_clip(const char *dir, const char *name, clip_t *out, int *n, int max)
{
    if (*n >= max || !is_wav(name))
        return;
    char path[800];
    clips_path(dir, name, path, sizeof path);
    struct stat st;
    if (stat(path, &st) != 0 || (st.st_mode & S_IFMT) != S_IFREG)
        return;
    clip_t *c = &out[(*n)++];
    snprintf(c->name, sizeof c->name, "%s", name);
    c->mtime = (int64_t)st.st_mtime;
    c->duration_ms = wav_duration_ms(path);
}

int clips_list(const char *dir, clip_t *out, int max)
{
    int n = 0;
#if defined(_WIN32)
    char pattern[800];
    snprintf(pattern, sizeof pattern, "%s\\*.wav", dir);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pattern, &fd);
    if (h == -1)
        return 0;
    do {
        add_clip(dir, fd.name, out, &n, max);
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
#else
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
        add_clip(dir, e->d_name, out, &n, max);
    closedir(d);
#endif
    qsort(out, (size_t)n, sizeof *out, compare_clips);
    return n;
}

bool clips_new_name(const char *dir, time_t t, char *out, size_t size)
{
    struct tm tm;
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char base[40];
    snprintf(base, sizeof base, "rec-%04d%02d%02d-%02d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    for (int i = 1; i < 100; i++) {
        if (i == 1)
            snprintf(out, size, "%s.wav", base);
        else
            snprintf(out, size, "%s-%d.wav", base, i);
        char path[800];
        clips_path(dir, out, path, sizeof path);
        struct stat st;
        if (stat(path, &st) != 0)
            return true;
    }
    return false;
}

bool clips_delete(const char *dir, const char *name)
{
    char path[800];
    clips_path(dir, name, path, sizeof path);
    return remove(path) == 0;
}

static bool digits(const char *s, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return false;
    return true;
}

void clips_title(const char *name, char *out, size_t size)
{
    size_t n = strlen(name);
    size_t stem = n >= 4 ? n - 4 : n;       /* .wav を取った長さ（is_wav の名前だけが来る） */
    /* rec-YYYYMMDD-HHMMSS[-k].wav */
    if (stem >= 19 && strncmp(name, "rec-", 4) == 0 && digits(name + 4, 8) && name[12] == '-' && digits(name + 13, 6)
        && (stem == 19 || name[19] == '-')) {
        const char *s = name + 4;
        int len = snprintf(out, size, "%.4s-%.2s-%.2s  %.2s:%.2s:%.2s", s, s + 4, s + 6, s + 9, s + 11, s + 13);
        if (stem > 19 && len > 0 && (size_t)len < size)
            snprintf(out + len, size - (size_t)len, " (%.*s)", (int)(stem - 20), name + 20);
        return;
    }
    snprintf(out, size, "%.*s", (int)stem, name);
}

void clips_format_time(long ms, bool tenths, char *out, size_t size)
{
    if (ms < 0) {
        snprintf(out, size, "--:--");
        return;
    }
    long s = ms / 1000;
    long h = s / 3600, m = s / 60 % 60, sec = s % 60;
    int len;
    if (h > 0)
        len = snprintf(out, size, "%ld:%02ld:%02ld", h, m, sec);
    else
        len = snprintf(out, size, "%ld:%02ld", m, sec);
    if (tenths && len > 0 && (size_t)len < size)
        snprintf(out + len, size - (size_t)len, ".%ld", ms / 100 % 10);
}
