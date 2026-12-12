/* Linux の Write / Agent 用。実行先に libanthy がなくても SKK で起動できるようにする。 */
#include "anthy_backend.h"
#include "text.h"
#include <anthy/anthy.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

struct write_anthy {
    void *lib;
    anthy_context_t ctx;
    bool initialized;
    __typeof__(anthy_init) *init;
    __typeof__(anthy_set_personality) *set_personality;
    __typeof__(anthy_quit) *quit;
    __typeof__(anthy_create_context) *create_context;
    __typeof__(anthy_release_context) *release_context;
    __typeof__(anthy_context_set_encoding) *context_set_encoding;
    __typeof__(anthy_set_string) *set_string;
    __typeof__(anthy_get_stat) *get_stat;
    __typeof__(anthy_get_segment_stat) *get_segment_stat;
    __typeof__(anthy_get_segment) *get_segment;
    __typeof__(anthy_resize_segment) *resize_segment;
    __typeof__(anthy_commit_segment) *commit_segment;
};

void backend_close(kkc_t *k)
{
    struct write_anthy *a = k->anthy;
    if (!a)
        return;
    if (a->ctx)
        a->release_context(a->ctx);
    if (a->initialized)
        a->quit();
    if (a->lib)
        dlclose(a->lib);
    free(a);
    k->anthy = NULL;
}

bool kkc_open_anthy_profile(kkc_t *k, const char *profile)
{
    struct write_anthy *a = calloc(1, sizeof *a);
    if (!a)
        return false;
    k->anthy = a;
    a->lib = dlopen("libanthy.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!a->lib)
        a->lib = dlopen("libanthy.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!a->lib)
        goto fail;
#define LOAD(name) if (!(a->name = dlsym(a->lib, "anthy_" #name))) goto fail
    LOAD(init);
    LOAD(set_personality);
    LOAD(quit);
    LOAD(create_context);
    LOAD(release_context);
    LOAD(context_set_encoding);
    LOAD(set_string);
    LOAD(get_stat);
    LOAD(get_segment_stat);
    LOAD(get_segment);
    LOAD(resize_segment);
    LOAD(commit_segment);
#undef LOAD
    if (a->init() != 0)
        goto fail;
    a->initialized = true;
    /* ほかのアプリの学習履歴と混ぜない。 */
    if (a->set_personality(profile) < 0)
        goto fail;
    a->ctx = a->create_context();
    if (!a->ctx || a->context_set_encoding(a->ctx, ANTHY_UTF8_ENCODING) != ANTHY_UTF8_ENCODING)
        goto fail;
    return true;
fail:
    backend_close(k);
    return false;
}

/* Anthy の文節長は文字数。Write のカーソルと文節位置は UTF-8 のバイト数。
 * 候補番号は確定時にそのまま Anthy に戻すので、途中の候補を飛ばさない。 */
static bool read_segments(kkc_t *k)
{
    struct write_anthy *a = k->anthy;
    struct anthy_conv_stat st;
    if (a->get_stat(a->ctx, &st) || st.nr_segment <= 0 || st.nr_segment > KKC_MAX_SEG)
        return false;
    int off = 0;
    for (int i = 0; i < st.nr_segment; i++) {
        struct anthy_segment_stat info;
        if (a->get_segment_stat(a->ctx, i, &info) || info.seg_len < 1 || info.nr_candidate < 1)
            return false;
        kkc_seg_t *s = &k->seg[i];
        s->start = off;
        for (int j = 0; j < info.seg_len; j++) {
            unsigned cp;
            if (off >= k->reading_len)
                return false;
            off += utf8_decode(k->reading + off, k->reading_len - off, &cp);
        }
        s->len = off - s->start;
        k->nseg = i + 1;
        for (int j = 0; j < info.nr_candidate && j < KKC_MAX_CAND; j++) {
            char buf[KKC_READING_MAX * 2];
            int len = a->get_segment(a->ctx, i, j, buf, sizeof buf);
            if (len <= 0 || (size_t)len >= sizeof buf)
                break;
            buf[len] = 0;
            if (!(s->cand[j] = strdup(buf)))
                return false;
            s->count++;
        }
        if (!s->count)
            return false;
    }
    return off == k->reading_len;
}

bool backend_convert(kkc_t *k)
{
    struct write_anthy *a = k->anthy;
    if (a->set_string(a->ctx, k->reading) == 0 && read_segments(k))
        return true;
    kkc_clear(k);
    return false;
}

void backend_resize(kkc_t *k, int delta)
{
    struct write_anthy *a = k->anthy;
    int first = k->focus;
    struct anthy_segment_stat info;
    if (a->get_segment_stat(a->ctx, first, &info) ||
        (delta < 0 && (info.seg_len <= 1 || k->nseg == KKC_MAX_SEG)) ||
        (delta > 0 && first == k->nseg - 1))
        return;
    /* 取り込み失敗時にも入力を失わないよう、成功するまで現在の候補を保持する。 */
    kkc_t *next = calloc(1, sizeof *next);
    if (!next)
        return;
    next->anthy = a;
    memcpy(next->reading, k->reading, k->reading_len + 1);
    next->reading_len = k->reading_len;
    a->resize_segment(a->ctx, first, delta);
    if (read_segments(next)) {
        for (int i = 0; i < first && i < next->nseg; i++) {
            const char *picked = k->seg[i].cand[k->seg[i].sel];
            for (int j = 0; j < next->seg[i].count; j++)
                if (!strcmp(picked, next->seg[i].cand[j]))
                    next->seg[i].sel = j;
        }
        kkc_clear(k);
        memcpy(k->seg, next->seg, sizeof k->seg);
        k->nseg = next->nseg;
        k->focus = first < k->nseg ? first : k->nseg - 1;
        k->reading_len = next->reading_len;
        memcpy(k->reading, next->reading, k->reading_len + 1);
    } else {
        kkc_clear(next);
        a->resize_segment(a->ctx, first, -delta);
    }
    free(next);
}

void backend_commit(kkc_t *k)
{
    struct write_anthy *a = k->anthy;
    for (int i = 0; i < k->nseg; i++)
        a->commit_segment(a->ctx, i, k->seg[i].sel);
}
