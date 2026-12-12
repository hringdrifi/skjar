/*
 * かな漢字変換。Linux では Anthy を優先。以下はフォールバックの仕組み。SKK の辞書（dict.h）を引いて、読みを文節に分け、文節ごとの候補を出す。
 * LVGL を使わない。
 *
 * 文法の知識や単語のつながりの確率は持たない。やっているのは：
 *   - 読みを、辞書にある語で、文節の数が一番少なくなるように切る（辞書にない 1 文字は、助詞のほかは
 *     2 つ分に数える。辞書にない字が続くところは、1 つの文節にまとめる）
 *   - 送りがなのある語は「語幹 ＋ 送りがなの最初の子音」で引く（かく → かk → 書 ＋ く）。送りがなは、
 *     よくある活用の形だけを認める（辞書にない切り方で、でたらめな漢字が出ないように）
 *   - 助詞や「です」「する」など、ひらがなで書くことが多い語は、ひらがなを最初の候補にする
 *   - 選んだ候補を覚えて、次からその読みの最初の候補にする
 * 文節の切り方が違うときは、使う人が伸ばす・縮める（kkc_resize）。
 */
#ifndef SKJAR_WRITE_KKC_H
#define SKJAR_WRITE_KKC_H

#include <stdbool.h>
#include <stddef.h>

#include "dict.h"

#define KKC_READING_MAX 512     /* 読みのバイト数の上限（'\0' を含む） */
#define KKC_MAX_SEG     32
#define KKC_MAX_CAND    120

typedef struct {
    int start;                  /* 読みの中の位置と長さ（バイト） */
    int len;
    int count;
    int sel;                    /* 選んでいる候補 */
    char *cand[KKC_MAX_CAND];
} kkc_seg_t;

typedef struct {
    char *reading;
    char *word;
} kkc_learn_t;

typedef struct {
    struct write_anthy *anthy;  /* Linux の Write だけが開く */
    const dict_t *dict;
    char reading[KKC_READING_MAX];
    int reading_len;
    kkc_seg_t seg[KKC_MAX_SEG];
    int nseg;
    int focus;                  /* 候補を選んでいる文節 */
    kkc_learn_t *learn;         /* 新しいものが後ろ */
    int learn_count;
    int learn_cap;
    bool learn_dirty;
} kkc_t;

void kkc_init(kkc_t *k, const dict_t *dict);
bool kkc_open_anthy(kkc_t *k);
void kkc_free(kkc_t *k);
/* 初期化済みで辞書をまだ読んでいないときに呼ぶ。 */
bool kkc_open_anthy_profile(kkc_t *k, const char *profile);

/* 読み（ひらがな。記号や英数字が混ざってもよい）を変換する。文節ができたら true */
bool kkc_convert(kkc_t *k, const char *reading);
void kkc_clear(kkc_t *k);

void kkc_focus(kkc_t *k, int delta);        /* 文節を移る */
void kkc_select(kkc_t *k, int delta);       /* 候補を送る（端で反対の端へ回る） */
void kkc_pick(kkc_t *k, int index);         /* 候補を番号で選ぶ */
void kkc_resize(kkc_t *k, int delta);       /* 文節を 1 文字伸ばす（＋1）・縮める（−1）。後ろは切り直す */

/* 選んでいる候補をつなげたもの。out に入れたバイト数を返す */
size_t kkc_result(const kkc_t *k, char *out, size_t out_size);
/* 確定：選んだ候補を覚える */
void kkc_commit(kkc_t *k);

/* 覚えた候補のファイル（1 行に「読み<TAB>語」）。なくてもよい */
void kkc_learn_load(kkc_t *k, const char *path);
bool kkc_learn_save(kkc_t *k, const char *path);

#endif /* SKJAR_WRITE_KKC_H */
