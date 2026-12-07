/*
 * 音楽を鳴らす側（music.c から使う）。OS ごとに違う：
 *   Linux（実機）：ffmpeg で復号した音を、パイプで aplay に渡す（ffmpeg … -f wav - | aplay）。
 *                  一時停止は、2 つの子プロセスを止める（SIGSTOP）・動かす（SIGCONT）。
 *                  音量は amixer で ALSA のコントロールを変える。
 *   Windows（試すとき）：ffplay（ffmpeg に付いてくる）。音量は、曲を始めるときにだけ効く。
 * 同時に鳴らすのは 1 曲だけ。テスト（tests/music_test.c）では、にせものに差し替える。
 */
#ifndef SKJAR_MUSIC_PLAYER_H
#define SKJAR_MUSIC_PLAYER_H

#include <stdbool.h>
#include <stdint.h>

/* dir と、その下のフォルダ（4 段まで）の音楽のファイル（music_is_audio_file）を探す。
 * *paths に、パス（UTF-8。malloc したもの）の並び（malloc したもの）を入れて、数を返す。順は決めない */
int player_scan(const char *dir, char ***paths);

/* path を頭から鳴らす（鳴っていたものは止める）。volume は 0〜100。動かせたら true */
bool player_start(const char *path, int volume);
void player_pause(bool paused);
void player_stop(void);
/* まだ鳴っているか（一時停止の間も true）。曲が終わったら false */
bool player_running(void);

/* 音量（0〜100）。mixer は ALSA のコントロールの名前（設定の music_mixer）。
 * 100 が 0 dB、1 下げるごとに 0.5 dB 下がり、0 は一番小さい値（無音） */
void player_set_volume(const char *mixer, int volume);

uint32_t player_now_ms(void);   /* 単調増加のミリ秒 */

#endif /* SKJAR_MUSIC_PLAYER_H */
