/*
 * 話した声を、Muse に送る形にする（skjar-muse 用）。48 kHz で受け、直流を取り、16 kHz に落としてためる。
 * マイクの声はとても小さいので、終わってから、いちばん大きい所に合わせて全体を上げる。
 * LVGL もマイクも使わないので、画面なしで試せる（tests/pcm_test.c）。
 */
#ifndef SKJAR_MUSE_PCM_H
#define SKJAR_MUSE_PCM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PCM_RATE        16000
#define PCM_SECONDS_MAX 60      /* 1.9 MB。SDK の上限は 2 MiB */

bool pcm_begin(void);           /* 場所を取る。取れなければ false */
bool pcm_feed(const int16_t *in, int n);    /* 48 kHz のサンプル。いっぱいになったら false */
int pcm_count(void);            /* たまった 16 kHz のサンプルの数 */
float pcm_level(void);          /* いまの声の大きさ。0（静か）〜 1 */
/* 音量をそろえて 16 ビットにする。何も聞こえなければ（マイクが黙っていれば）false */
bool pcm_finish(void);
const int16_t *pcm_samples(void);           /* pcm_finish のあと */
void pcm_free(void);

/* n バイトを base64 にする。out には (n + 2) / 3 * 4 + 1 バイトが要る。書いた字数を返す */
size_t pcm_base64(const void *data, size_t n, char *out);

#endif /* SKJAR_MUSE_PCM_H */
