/*
 * ローマ字 → ひらがな。LVGL を使わない。
 *
 * 1 打ずつ渡す。かなになった分が out に出て、まだ決まらないローマ字（"k"、"sh" など）は pending に残る。
 * 対応：ヘボン式と訓令式のよくある綴り、小さい字（xa / la、xtu / ltu）、促音（子音を重ねる）、
 * 撥音（nn、n'、n ＋ 子音）、長音（-）、句読点とかっこ（, . [ ] など → 、。「」）。
 * かなにならない字（数字、大文字、記号）は、そのまま出す。
 */
#ifndef SKJAR_WRITE_ROMAJI_H
#define SKJAR_WRITE_ROMAJI_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char pending[8];
} romaji_t;

void romaji_reset(romaji_t *r);
/* 1 打（0x20〜0x7E）を渡す。out に出したバイト数を返す（'\0' で終える。out_size は 16 以上） */
size_t romaji_feed(romaji_t *r, char c, char *out, size_t out_size);
/* 残りを出し切る（"n" は「ん」、ほかはそのまま）。変換や確定の前に呼ぶ */
size_t romaji_flush(romaji_t *r, char *out, size_t out_size);
/* 残りの最後の 1 打を消す。消せたら true */
bool romaji_backspace(romaji_t *r);

/* ひらがなをカタカナにする（ほかの字はそのまま）。out に入れたバイト数を返す */
size_t kana_to_katakana(const char *in, size_t len, char *out, size_t out_size);
/* ひらがな（U+3041〜U+3096）と長音「ー」だけでできているか（空なら false） */
bool kana_is_hiragana(const char *s, size_t len);

#endif /* SKJAR_WRITE_ROMAJI_H */
