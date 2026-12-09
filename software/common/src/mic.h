/*
 * マイクから 48 kHz・16 ビット・モノラルで読む（待たない）。
 *
 * Linux（実機）：arecord を子のプロセスで動かし、その出力をパイプで読む。録音の既定のデバイスは
 *   /etc/asound.conf（dsnoop ＋ plug。マイク ICS-43434 の左のスロット）が 48 kHz・モノラルに変えて見せる
 *   （software/os/drivers/skjar-sound/README.md）。
 * Windows：waveIn（既定の録音デバイス）。
 * どちらでも、本物のマイクの代わりに、決まった高さの音を作って返せる（mic_open_tone。確認用）。
 *
 * アプリが共有する（skjar-neko の耳など）。同時に開けるのは 1 つだけ。
 */
#ifndef SKJAR_MIC_H
#define SKJAR_MIC_H

#include <stdbool.h>
#include <stdint.h>

#define MIC_RATE 48000

/* device は arecord の -D（NULL なら既定）。Windows では使わない。開けたら true */
bool mic_open(const char *device);
/* 本物のマイクの代わりに、hz の音（倍音を含む、楽器に似た音）を作る */
void mic_open_tone(double hz);
/* たまっているサンプルを最大 max 個読む（待たない）。読んだ数を返す。止まったら −1。
 * 作る音のときは、elapsed_ms（前に読んでからの時間）の分を作る。本物のマイクでは elapsed_ms を見ない */
int mic_read(int16_t *out, int max, uint32_t elapsed_ms);
void mic_close(void);

#endif /* SKJAR_MIC_H */
