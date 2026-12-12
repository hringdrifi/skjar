/*
 * エンジンの音を鳴らし続ける（別のスレッドで engine_render を呼んで、出す）。
 *
 * Linux（実機）：aplay を子のプロセスで動かし（48 kHz・16 ビット・ステレオの raw）、パイプに書く。
 *   既定の再生デバイスは /etc/asound.conf の dmix ＋ plug（software/os/drivers/skjar-sound/README.md）。
 *   パイプにたまる量で遅れが決まるので、パイプを 4 KiB（約 21 ms）に縮め、aplay の側のバッファも 30 ms にする。
 * Windows：waveOut（20 ms × 4 のバッファ）。
 *
 * 画面の側がエンジンを変えるときは、audio_lock と audio_unlock で囲む（鳴らす側は、作る間だけロックを取る）。
 */
#ifndef SKJAR_LOOP_AUDIO_OUT_H
#define SKJAR_LOOP_AUDIO_OUT_H

#include <stdbool.h>

#include "engine.h"

/* device は aplay の -D（NULL なら既定）。Windows では使わない。鳴らし始められたら true */
bool audio_open(engine_t *e, const char *device);
void audio_close(void);

/* 鳴らす側が止まったら（aplay が終わった、など）true */
bool audio_failed(void);

void audio_lock(void);
void audio_unlock(void);

#endif /* SKJAR_LOOP_AUDIO_OUT_H */
