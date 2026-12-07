#include "dict.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <errno.h>
#include <iconv.h>
#endif

#include "files.h"
#include "text.h"

#define DICT_MAX_BYTES (64u * 1024u * 1024u)

typedef struct {
    uint32_t key;       /* text の中の位置 */
    uint32_t cands;
    uint16_t key_len;
    uint32_t cands_len;
} entry_t;

struct dict {
    char *text;
    size_t len;
    entry_t *entries;
    size_t count;
};

static const char *sort_text;

static int compare_keys(const char *a, size_t a_len, const char *b, size_t b_len)
{
    size_t n = a_len < b_len ? a_len : b_len;
    int c = memcmp(a, b, n);
    if (c)
        return c;
    return a_len < b_len ? -1 : a_len > b_len ? 1 : 0;
}

static int compare_entries(const void *pa, const void *pb)
{
    const entry_t *a = pa;
    const entry_t *b = pb;
    return compare_keys(sort_text + a->key, a->key_len, sort_text + b->key, b->key_len);
}

static bool is_utf8(const char *s, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned cp;
        int n = utf8_decode(s + i, len - i, &cp);
        if (cp == 0xFFFD && n == 1)
            return false;
        i += (size_t)n;
    }
    return true;
}

/* EUC-JP を UTF-8 にする。malloc した中身を返す（できなければ NULL） */
static char *eucjp_to_utf8(const char *in, size_t len, size_t *out_len)
{
#if defined(_WIN32)
    int wide_len = MultiByteToWideChar(20932, 0, in, (int)len, NULL, 0);
    if (wide_len <= 0)
        return NULL;
    wchar_t *wide = malloc(sizeof(wchar_t) * (size_t)wide_len);
    if (!wide)
        return NULL;
    MultiByteToWideChar(20932, 0, in, (int)len, wide, wide_len);
    int n = WideCharToMultiByte(CP_UTF8, 0, wide, wide_len, NULL, 0, NULL, NULL);
    char *out = n > 0 ? malloc((size_t)n + 1) : NULL;
    if (out) {
        WideCharToMultiByte(CP_UTF8, 0, wide, wide_len, out, n, NULL, NULL);
        out[n] = '\0';
        *out_len = (size_t)n;
    }
    free(wide);
    return out;
#else
    iconv_t cd = iconv_open("UTF-8", "EUC-JP");
    if (cd == (iconv_t)-1)
        return NULL;
    size_t cap = len * 2 + 16;
    char *out = malloc(cap + 1);
    if (!out) {
        iconv_close(cd);
        return NULL;
    }
    char *src = (char *)in;
    size_t src_left = len;
    char *dst = out;
    size_t dst_left = cap;
    while (src_left > 0) {
        if (iconv(cd, &src, &src_left, &dst, &dst_left) != (size_t)-1)
            break;
        if (errno == E2BIG)
            break;
        /* 変換できないバイトは飛ばす */
        src++;
        src_left--;
    }
    iconv_close(cd);
    *out_len = (size_t)(dst - out);
    out[*out_len] = '\0';
    return out;
#endif
}

/* text（malloc したもの）を受け取って、辞書にする */
static dict_t *build(char *text, size_t len)
{
    dict_t *d = calloc(1, sizeof *d);
    if (!d) {
        free(text);
        return NULL;
    }
    d->text = text;
    d->len = len;
    size_t lines = 1;
    for (size_t i = 0; i < len; i++)
        lines += text[i] == '\n';
    d->entries = malloc(sizeof(entry_t) * lines);
    if (!d->entries) {
        dict_free(d);
        return NULL;
    }
    size_t at = 0;
    while (at < len) {
        const char *nl = memchr(text + at, '\n', len - at);
        size_t end = nl ? (size_t)(nl - text) : len;
        size_t line_end = end;
        if (line_end > at && text[line_end - 1] == '\r')
            line_end--;
        const char *sp = memchr(text + at, ' ', line_end - at);
        if (text[at] != ';' && sp && sp > text + at && sp + 1 < text + line_end && sp[1] == '/' &&
            (size_t)(sp - (text + at)) < 0xFFFF) {
            entry_t *e = &d->entries[d->count++];
            e->key = (uint32_t)at;
            e->key_len = (uint16_t)(sp - (text + at));
            e->cands = (uint32_t)(sp + 1 - text);
            e->cands_len = (uint32_t)(text + line_end - (sp + 1));
        }
        at = end + 1;
    }
    sort_text = d->text;
    qsort(d->entries, d->count, sizeof(entry_t), compare_entries);
    return d;
}

dict_t *dict_from_text(const char *text, size_t len)
{
    char *copy = malloc(len + 1);
    if (!copy)
        return NULL;
    memcpy(copy, text, len);
    copy[len] = '\0';
    return build(copy, len);
}

dict_t *dict_load(const char *path)
{
    char *raw = NULL;
    size_t len = 0;
    if (!file_read_all(path, &raw, &len, DICT_MAX_BYTES) || len == 0) {
        free(raw);
        return NULL;
    }
    if (!is_utf8(raw, len)) {
        size_t out_len = 0;
        char *utf8 = eucjp_to_utf8(raw, len, &out_len);
        free(raw);
        if (!utf8)
            return NULL;
        raw = utf8;
        len = out_len;
    }
    return build(raw, len);
}

void dict_free(dict_t *d)
{
    if (!d)
        return;
    free(d->entries);
    free(d->text);
    free(d);
}

size_t dict_count(const dict_t *d)
{
    return d ? d->count : 0;
}

const char *dict_lookup(const dict_t *d, const char *key, size_t key_len, size_t *len)
{
    if (!d)
        return NULL;
    size_t lo = 0;
    size_t hi = d->count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const entry_t *e = &d->entries[mid];
        int c = compare_keys(d->text + e->key, e->key_len, key, key_len);
        if (c == 0) {
            *len = e->cands_len;
            return d->text + e->cands;
        }
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return NULL;
}

int dict_next_candidate(const char *cands, size_t len, size_t *pos, char *out, size_t out_size)
{
    while (*pos < len) {
        if (cands[*pos] == '/') {
            (*pos)++;
            continue;
        }
        size_t start = *pos;
        const char *slash = memchr(cands + start, '/', len - start);
        size_t end = slash ? (size_t)(slash - cands) : len;
        *pos = end;
        const char *note = memchr(cands + start, ';', end - start);
        size_t word_end = note ? (size_t)(note - cands) : end;
        size_t n = word_end - start;
        if (n == 0 || cands[start] == '(' || n + 1 > out_size)
            continue;
        memcpy(out, cands + start, n);
        out[n] = '\0';
        return 1;
    }
    return 0;
}
