/*
 * SKK の辞書（SKK-JISYO.L など）を読んで、見出しから候補を引く。LVGL を使わない。
 *
 * 辞書はリポジトリに入れない（SKK-JISYO.L は GPL。実機では `apt install skkdic` で
 * /usr/share/skk/SKK-JISYO.L に入る）。文字コードは EUC-JP（配布されているまま）でも UTF-8 でもよい：
 * UTF-8 として読めなければ EUC-JP とみなして変換する（Linux は iconv、Windows は Windows の変換）。
 *
 * 1 行が「見出し /候補1/候補2;注釈/…/」。見出しは、送りがなのない語は読みそのまま（かんじ）、
 * 送りがなのある語は「語幹の読み ＋ 送りがなの最初の子音」（書く → かk）。
 */
#ifndef SKJAR_WRITE_DICT_H
#define SKJAR_WRITE_DICT_H

#include <stddef.h>

typedef struct dict dict_t;

/* 読めなければ NULL */
dict_t *dict_load(const char *path);
/* メモリの上の中身から作る（テスト用。UTF-8） */
dict_t *dict_from_text(const char *text, size_t len);
void dict_free(dict_t *d);
size_t dict_count(const dict_t *d);

/* 見出し key の候補の並び（"/候補1/候補2/" の形。'\0' で終わらない）と、その長さ。なければ NULL */
const char *dict_lookup(const dict_t *d, const char *key, size_t key_len, size_t *len);

/* 候補の並びから 1 つずつ取り出す。*pos は 0 から始め、取り出すたびに進む。なくなったら false。
 * 注釈（; から後ろ）は落とし、Lisp の式の候補（"(" で始まる）は飛ばす */
int dict_next_candidate(const char *cands, size_t len, size_t *pos, char *out, size_t out_size);

#endif /* SKJAR_WRITE_DICT_H */
