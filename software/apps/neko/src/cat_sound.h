/*
 * 猫の鳴き声を合成して .wav に書き、鳴らす（音のファイルはリポジトリに入れない）。
 *
 * 「ニャー」：声の高さが上がって下がり、母音が イ → ア → ウ と動く（倍音を足して、口の形の山で重みを付ける）。
 *   高さと長さを変えた CAT_MEOW_COUNT 種類。
 * 「シャー」：高い音の多い雑音を、強く始めて少し揺らしながら消す。
 *
 * 鳴らすのは platform_audio_play（Linux は aplay、Windows は PlaySound）。前の音は止める。
 */
#ifndef SKJAR_CAT_SOUND_H
#define SKJAR_CAT_SOUND_H

#include <stdbool.h>

#define CAT_MEOW_COUNT 5

/* 一時フォルダに .wav を書く。書けなければ false（音なしで動く） */
bool cat_sound_init(void);
void cat_sound_meow(int variant);       /* 0〜CAT_MEOW_COUNT−1 */
void cat_sound_hiss(void);
/* 鳴っている音を止め、書いた .wav を消す */
void cat_sound_cleanup(void);

/* path に .wav を書く（確認用。kind は "meow0"〜 か "hiss"） */
bool cat_sound_write(const char *path, const char *kind);

#endif /* SKJAR_CAT_SOUND_H */
