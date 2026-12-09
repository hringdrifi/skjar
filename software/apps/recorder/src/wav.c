#include "wav.h"

#include <stdlib.h>
#include <string.h>

#define HEADER_BYTES 44

static void put_le(unsigned char *p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

static uint32_t get_le(const unsigned char *p, int bytes)
{
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++)
        v |= (uint32_t)p[i] << (8 * i);
    return v;
}

static bool write_header(wav_writer_t *w)
{
    unsigned char h[HEADER_BYTES];
    uint32_t data = w->samples * 2;
    memcpy(h, "RIFF", 4);
    put_le(h + 4, 36 + data, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);              /* fmt の大きさ */
    put_le(h + 20, 1, 2);               /* PCM */
    put_le(h + 22, 1, 2);               /* モノラル */
    put_le(h + 24, w->rate, 4);
    put_le(h + 28, w->rate * 2, 4);     /* 1 秒のバイト数 */
    put_le(h + 32, 2, 2);               /* 1 サンプルのバイト数 */
    put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, data, 4);
    long here = ftell(w->f);
    if (fseek(w->f, 0, SEEK_SET) != 0)
        return false;
    bool ok = fwrite(h, 1, sizeof h, w->f) == sizeof h;
    if (here > HEADER_BYTES)
        fseek(w->f, here, SEEK_SET);
    fflush(w->f);
    return ok;
}

bool wav_open(wav_writer_t *w, const char *path, uint32_t rate)
{
    memset(w, 0, sizeof *w);
    w->rate = rate;
    w->f = fopen(path, "wb");
    if (!w->f)
        return false;
    if (!write_header(w)) {
        fclose(w->f);
        w->f = NULL;
        return false;
    }
    return true;
}

bool wav_write(wav_writer_t *w, const int16_t *samples, int count)
{
    if (!w->f || count <= 0)
        return w->f != NULL;
    unsigned char buf[2048];
    int done = 0;
    while (done < count) {
        int n = count - done;
        if (n > (int)sizeof buf / 2)
            n = (int)sizeof buf / 2;
        for (int i = 0; i < n; i++)
            put_le(buf + 2 * i, (uint16_t)samples[done + i], 2);   /* little endian で書く */
        if (fwrite(buf, 2, (size_t)n, w->f) != (size_t)n)
            return false;
        done += n;
    }
    w->samples += (uint32_t)count;
    w->unsynced += (uint32_t)count;
    if (w->unsynced >= w->rate) {
        w->unsynced = 0;
        return write_header(w);
    }
    return true;
}

bool wav_close(wav_writer_t *w)
{
    if (!w->f)
        return false;
    bool ok = write_header(w);
    ok = fclose(w->f) == 0 && ok;
    w->f = NULL;
    return ok;
}

/* 見つけたチャンクの大きさを返し、ファイルの位置をチャンクの中身の頭にする。見つからなければ false */
static bool find_chunk(FILE *f, const char *id, uint32_t *size)
{
    unsigned char h[8];
    while (fread(h, 1, 8, f) == 8) {
        uint32_t n = get_le(h + 4, 4);
        if (memcmp(h, id, 4) == 0) {
            *size = n;
            return true;
        }
        if (fseek(f, (long)(n + (n & 1)), SEEK_CUR) != 0)
            return false;
    }
    return false;
}

bool wav_read_info(const char *path, wav_info_t *info)
{
    memset(info, 0, sizeof *info);
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    bool ok = false;
    unsigned char h[16];
    uint32_t size;
    uint32_t riff = 0;
    bool riff_ok = fread(h, 1, 12, f) == 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0;
    if (riff_ok)
        riff = get_le(h + 4, 4);
    if (riff_ok && find_chunk(f, "fmt ", &size) && size >= 16 && fread(h, 1, 16, f) == 16) {
        info->channels = (int)get_le(h + 2, 2);
        info->rate = get_le(h + 4, 4);
        info->bits = (int)get_le(h + 14, 2);
        if (fseek(f, (long)(size - 16 + (size & 1)), SEEK_CUR) == 0 && find_chunk(f, "data", &size)) {
            info->data_offset = (uint32_t)ftell(f);
            fseek(f, 0, SEEK_END);
            long end = ftell(f);
            uint32_t rest = end > (long)info->data_offset ? (uint32_t)(end - (long)info->data_offset) : 0;
            /* 書いている途中で落ちたファイル：頭の大きさが 0 か古い（RIFF の大きさより後ろにも音がある）。
             * ほかのチャンクが data の後ろにあるふつうのファイルは、RIFF の大きさがファイルの終わりまである */
            if (size == 0 || size > rest || (uint32_t)end > riff + 8)
                size = rest;
            int frame = info->channels * info->bits / 8;
            if (info->rate > 0 && frame > 0) {
                info->frames = size / (uint32_t)frame;
                ok = true;
            }
        }
    }
    fclose(f);
    return ok;
}

long wav_duration_ms(const char *path)
{
    wav_info_t info;
    if (!wav_read_info(path, &info))
        return -1;
    return (long)((uint64_t)info.frames * 1000 / info.rate);
}

bool wav_overview(const char *path, int count, uint16_t *peaks)
{
    memset(peaks, 0, (size_t)count * sizeof *peaks);
    wav_info_t info;
    if (!wav_read_info(path, &info) || info.bits != 16 || count <= 0)
        return false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    const int frame = info.channels * 2;
    /* 区間ごとに、頭から最大 20 ms を読む（区間が短ければ区間全部） */
    uint32_t per = info.frames / (uint32_t)count;
    uint32_t take = info.rate / 50;
    if (take > per)
        take = per;
    unsigned char buf[4096];
    for (int b = 0; b < count && take > 0; b++) {
        uint32_t first = (uint32_t)((uint64_t)info.frames * (uint32_t)b / (uint32_t)count);
        if (fseek(f, (long)(info.data_offset + first * (uint32_t)frame), SEEK_SET) != 0)
            break;
        uint32_t left = take;
        int peak = 0;
        while (left > 0) {
            uint32_t n = left;
            if (n > sizeof buf / (uint32_t)frame)
                n = sizeof buf / (uint32_t)frame;
            size_t got = fread(buf, (size_t)frame, n, f);
            for (size_t i = 0; i < got; i++) {
                int v = (int16_t)get_le(buf + i * (size_t)frame, 2);   /* 1 チャンネル目だけ見る */
                if (v < 0)
                    v = -v;
                if (v > peak)
                    peak = v;
            }
            if (got < n)
                break;
            left -= n;
        }
        peaks[b] = (uint16_t)(peak > 32767 ? 32767 : peak);
    }
    fclose(f);
    return true;
}
