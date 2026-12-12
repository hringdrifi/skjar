#include "sample.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine.h"

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#define SEP "\\"
#else
#include <dirent.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#define SEP "/"
#endif

static uint32_t get_le(const unsigned char *p, int bytes)
{
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++)
        v |= (uint32_t)p[i] << (8 * i);
    return v;
}

static void put_le(unsigned char *p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

/* ピークを −1 dBFS にそろえる（無音ならそのまま） */
static void normalize(float *data, int frames)
{
    float peak = 0.0f;
    for (int i = 0; i < frames; i++)
        if (fabsf(data[i]) > peak)
            peak = fabsf(data[i]);
    if (peak < 1e-6f)
        return;
    float g = 0.89f / peak;
    for (int i = 0; i < frames; i++)
        data[i] *= g;
}

float *sample_load_wav(const char *path, int *frames)
{
    *frames = 0;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0) {
        fclose(f);
        return NULL;
    }
    int channels = 0, bits = 0;
    uint32_t rate = 0, data_bytes = 0;
    bool have_fmt = false, have_data = false;
    unsigned char ch[8];
    while (fread(ch, 1, 8, f) == 8) {
        uint32_t size = get_le(ch + 4, 4);
        if (memcmp(ch, "fmt ", 4) == 0 && size >= 16) {
            unsigned char fmt[16];
            if (fread(fmt, 1, 16, f) != 16)
                break;
            if (get_le(fmt, 2) != 1)        /* PCM だけ */
                break;
            channels = (int)get_le(fmt + 2, 2);
            rate = get_le(fmt + 4, 4);
            bits = (int)get_le(fmt + 14, 2);
            have_fmt = true;
            fseek(f, (long)(size - 16 + (size & 1)), SEEK_CUR);
        } else if (memcmp(ch, "data", 4) == 0) {
            data_bytes = size;
            have_data = true;
            break;
        } else {
            fseek(f, (long)(size + (size & 1)), SEEK_CUR);
        }
    }
    if (!have_fmt || !have_data || bits != 16 || channels < 1 || channels > 2 || rate < 4000 || rate > 192000) {
        fclose(f);
        return NULL;
    }
    /* 書いている途中で落ちた .wav（data の大きさが 0 か大きすぎる）は、ファイルの残りを data とみなす */
    long here = ftell(f);
    fseek(f, 0, SEEK_END);
    long rest = ftell(f) - here;
    fseek(f, here, SEEK_SET);
    if (data_bytes == 0 || (long)data_bytes > rest)
        data_bytes = (uint32_t)(rest > 0 ? rest : 0);

    uint32_t in_frames = data_bytes / (uint32_t)(2 * channels);
    /* 読む長さを、直したあとの上限に合わせて切る */
    double ratio = (double)rate / ENGINE_RATE;
    uint32_t max_in = (uint32_t)(ENGINE_SAMPLE_MAX * ratio) + 2;
    if (in_frames > max_in)
        in_frames = max_in;
    if (in_frames == 0) {
        fclose(f);
        return NULL;
    }
    float *in = malloc(sizeof(float) * in_frames);
    unsigned char *raw = malloc((size_t)in_frames * 2 * channels);
    if (!in || !raw || fread(raw, (size_t)(2 * channels), in_frames, f) != in_frames) {
        free(in);
        free(raw);
        fclose(f);
        return NULL;
    }
    fclose(f);
    for (uint32_t i = 0; i < in_frames; i++) {
        float s = 0.0f;
        for (int c = 0; c < channels; c++)
            s += (int16_t)get_le(raw + (size_t)(i * channels + c) * 2, 2) / 32768.0f;
        in[i] = s / channels;
    }
    free(raw);

    if (rate == ENGINE_RATE) {
        *frames = (int)(in_frames > ENGINE_SAMPLE_MAX ? ENGINE_SAMPLE_MAX : in_frames);
        normalize(in, *frames);
        return in;
    }
    int out_frames = (int)floor((in_frames - 1) / ratio) + 1;
    if (out_frames > ENGINE_SAMPLE_MAX)
        out_frames = ENGINE_SAMPLE_MAX;
    float *out = malloc(sizeof(float) * (size_t)out_frames);
    if (!out) {
        free(in);
        return NULL;
    }
    for (int i = 0; i < out_frames; i++) {
        double x = i * ratio;
        uint32_t k = (uint32_t)x;
        float a = (float)(x - k);
        float s0 = in[k];
        float s1 = (k + 1 < in_frames) ? in[k + 1] : s0;
        out[i] = s0 + (s1 - s0) * a;
    }
    free(in);
    *frames = out_frames;
    normalize(out, out_frames);
    return out;
}

static bool pcm_header(FILE *f, int frames, int rate, int channels)
{
    unsigned char h[44];
    int samples = frames * channels;
    uint32_t bytes = (uint32_t)samples * 2;
    memcpy(h, "RIFF", 4);
    put_le(h + 4, 36 + bytes, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);
    put_le(h + 20, 1, 2);
    put_le(h + 22, channels, 2);
    put_le(h + 24, (uint32_t)rate, 4);
    put_le(h + 28, (uint32_t)rate * 2 * channels, 4);
    put_le(h + 32, 2 * channels, 2);
    put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, bytes, 4);
    return fwrite(h, 1, sizeof h, f) == sizeof h;
}

/* Render a private playback engine in blocks, including one second of decay. */
bool sample_bounce(const char *path, engine_t *e, int bars)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    int frames = (int)(engine_step_frames(e) * ENGINE_BAR * bars);
    bool ok = pcm_header(f, frames + ENGINE_RATE, ENGINE_RATE, 2);
    int16_t block[1024];
    unsigned char bytes[2048];
    engine_play(e);
    for (int left = frames + ENGINE_RATE; ok && left > 0;) {
        if (left == ENGINE_RATE)
            engine_stop(e);
        int n = left > ENGINE_RATE ? left - ENGINE_RATE : left;
        if (n > 512)
            n = 512;
        engine_render(e, block, n);
        for (int i = 0; i < 2 * n; i++)
            put_le(bytes + i * 2, (uint16_t)block[i], 2);
        ok = fwrite(bytes, 4, (size_t)n, f) == (size_t)n;
        left -= n;
    }
    return fclose(f) == 0 && ok;
}

static bool write_pcm(const char *path, const float *data, int frames, int rate, int channels)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    int samples = frames * channels;
    bool ok = pcm_header(f, frames, rate, channels);
    unsigned char buf[2048];
    for (int done = 0; ok && done < samples;) {
        int n = samples - done;
        if (n > (int)sizeof buf / 2)
            n = (int)sizeof buf / 2;
        for (int i = 0; i < n; i++) {
            float v = data[done + i];
            if (v > 1.0f)
                v = 1.0f;
            if (v < -1.0f)
                v = -1.0f;
            put_le(buf + 2 * i, (uint16_t)(int16_t)lrintf(v * 32767.0f), 2);
        }
        ok = fwrite(buf, 2, (size_t)n, f) == (size_t)n;
        done += n;
    }
    return fclose(f) == 0 && ok;
}

bool sample_save_wav(const char *path, const float *data, int frames, int rate)
{
    return write_pcm(path, data, frames, rate, 1);
}

bool sample_save_stereo(const char *path, const float *data, int frames, int rate)
{
    return write_pcm(path, data, frames, rate, 2);
}

int sample_trim_normalize(float *data, int frames)
{
    float peak = 0.0f;
    for (int i = 0; i < frames; i++)
        if (fabsf(data[i]) > peak)
            peak = fabsf(data[i]);
    if (peak < 1e-6f)
        return 0;
    float gate = peak * 0.01f;          /* −40 dB */
    int start = 0;
    while (start < frames && fabsf(data[start]) < gate)
        start++;
    /* 切った頭がプツッと鳴らないよう、少し（1 ms）前から始める */
    start = start > ENGINE_RATE / 1000 ? start - ENGINE_RATE / 1000 : 0;
    int n = frames - start;
    float g = 0.89f / peak;             /* −1 dBFS */
    for (int i = 0; i < n; i++)
        data[i] = data[start + i] * g;
    return n;
}

const char *sample_default_dir(void)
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

bool sample_make_dir(const char *dir)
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

static bool is_wav(const char *name)
{
    size_t n = strlen(name);
    if (n < 5 || n >= SAMPLE_NAME_MAX || name[0] == '.')
        return false;
    const char *e = name + n - 4;
    return e[0] == '.' && (e[1] == 'w' || e[1] == 'W') && (e[2] == 'a' || e[2] == 'A') && (e[3] == 'v' || e[3] == 'V');
}

typedef struct {
    char name[SAMPLE_NAME_MAX];
    long long mtime;
} entry_t;

static int compare_entries(const void *pa, const void *pb)
{
    const entry_t *a = pa, *b = pb;
    if (a->mtime != b->mtime)
        return a->mtime > b->mtime ? -1 : 1;
    return -strcmp(a->name, b->name);
}

static void add_entry(const char *dir, const char *name, entry_t *out, int *n, int max)
{
    if (*n >= max || !is_wav(name))
        return;
    char path[800];
    snprintf(path, sizeof path, "%s" SEP "%s", dir, name);
    struct stat st;
    if (stat(path, &st) != 0 || (st.st_mode & S_IFMT) != S_IFREG)
        return;
    snprintf(out[*n].name, SAMPLE_NAME_MAX, "%s", name);
    out[*n].mtime = (long long)st.st_mtime;
    (*n)++;
}

int sample_list(const char *dir, char (*names)[SAMPLE_NAME_MAX], int max)
{
    entry_t *list = malloc(sizeof(entry_t) * (size_t)(max > 0 ? max : 1));
    if (!list)
        return 0;
    int n = 0;
#if defined(_WIN32)
    char pattern[800];
    snprintf(pattern, sizeof pattern, "%s\\*.wav", dir);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pattern, &fd);
    if (h != -1) {
        do {
            add_entry(dir, fd.name, list, &n, max);
        } while (_findnext(h, &fd) == 0);
        _findclose(h);
    }
#else
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL)
            add_entry(dir, e->d_name, list, &n, max);
        closedir(d);
    }
#endif
    qsort(list, (size_t)n, sizeof *list, compare_entries);
    for (int i = 0; i < n; i++)
        memcpy(names[i], list[i].name, SAMPLE_NAME_MAX);
    free(list);
    return n;
}

bool sample_new_name(const char *dir, time_t t, char *out, size_t size)
{
    struct tm tm;
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char base[64];
    snprintf(base, sizeof base, "loop-%04d%02d%02d-%02d%02d%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    for (int k = 1; k < 100; k++) {
        if (k == 1)
            snprintf(out, size, "%s.wav", base);
        else
            snprintf(out, size, "%s-%d.wav", base, k);
        char path[800];
        snprintf(path, sizeof path, "%s" SEP "%s", dir, out);
        struct stat st;
        if (stat(path, &st) != 0)
            return true;
    }
    return false;
}

const char *sample_basename(const char *path)
{
    const char *a = strrchr(path, '/');
    const char *b = strrchr(path, '\\');
    const char *p = a > b ? a : b;
    return p ? p + 1 : path;
}
