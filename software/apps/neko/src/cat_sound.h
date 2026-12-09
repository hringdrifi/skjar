#ifndef SKJAR_CAT_SOUND_H
#define SKJAR_CAT_SOUND_H

#include <stdbool.h>

#define CAT_MEOW_COUNT 3

/* 一時フォルダに .wav を書く。書けなければ false（音なしで動く） */
bool cat_sound_init(void);
void cat_sound_meow(int variant);       /* 0〜CAT_MEOW_COUNT−1 */
void cat_sound_hiss(void);
/* 鳴っている音を止め、書いた .wav を消す */
void cat_sound_cleanup(void);

/* 鳴き声の長さ（ms。kind は "meow0"〜 か "hiss"。知らなければ 0） */
#include <stdint.h>
uint32_t cat_sound_ms(const char *kind);

/* path に .wav を書く（確認用。kind は "meow0"〜 か "hiss"） */
bool cat_sound_write(const char *path, const char *kind);

#endif /* SKJAR_CAT_SOUND_H */
