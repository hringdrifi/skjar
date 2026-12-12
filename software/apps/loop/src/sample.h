/*
 * サンプラーの音：.wav を読む・書く、マイクで録った音を整える。LVGL を使わない（テストする）。
 *
 * 読めるのは PCM の 16 ビット（モノラルかステレオ。ステレオは左右を平均する）、どの周波数でも
 * ENGINE_RATE に直す（線形補間）。長さは ENGINE_SAMPLE_MAX まで（長ければ切る）。
 * 読んだ音は、ピークを −1 dBFS にそろえる（Recorder で録った話し声は −60 dBFS 前後と小さいため）。
 *
 * サンプルの置き場所は、録音のアプリ（skjar-recorder）と同じホームの Recordings。
 * マイクで録った音は loop-YYYYMMDD-HHMMSS.wav として置く（Recorder の一覧にも出る）。
 */
#ifndef SKJAR_LOOP_SAMPLE_H
#define SKJAR_LOOP_SAMPLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "engine.h"

bool sample_bounce(const char *path, engine_t *e, int bars);

/* path の .wav を読む。読めたら ENGINE_RATE・モノラル・−1〜1 の配列（malloc。呼んだ側が free）を返し、
 * 長さを *frames に入れる。読めなければ NULL */
float *sample_load_wav(const char *path, int *frames);

/* 16 ビット・モノラルの .wav を書く。書けたら true */
bool sample_save_wav(const char *path, const float *data, int frames, int rate);

/* LR交互のステレオを書き出す。frames は左右の組数。 */
bool sample_save_stereo(const char *path, const float *data, int frames, int rate);

/* マイクで録った音を整える：頭の小さい音（ピークの −40 dB より小さいところ）を切り、ピークを −1 dBFS にそろえる。
 * 残った長さを返す（全部小さければ 0） */
int sample_trim_normalize(float *data, int frames);

/* 既定の置き場所（Linux：~/Recordings、Windows：%USERPROFILE%\Recordings） */
const char *sample_default_dir(void);
/* なければ作る（親は作らない）。あれば・作れたら true */
bool sample_make_dir(const char *dir);

/* dir の .wav の名前を新しい順に並べる（最大 max。各 SAMPLE_NAME_MAX 字）。数を返す */
#define SAMPLE_NAME_MAX 96
int sample_list(const char *dir, char (*names)[SAMPLE_NAME_MAX], int max);

/* 時刻 t に録った音の、まだない名前（loop-YYYYMMDD-HHMMSS.wav。あれば -2 …）を out へ */
bool sample_new_name(const char *dir, time_t t, char *out, size_t size);

/* path の最後の名前（フォルダを除く）を指す */
const char *sample_basename(const char *path);

#endif /* SKJAR_LOOP_SAMPLE_H */
