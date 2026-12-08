/* OS ごとに違う小物（時刻、待ち）。Linux と Windows */
#ifndef SKJAR_PLATFORM_H
#define SKJAR_PLATFORM_H

#include <stdint.h>
#include <time.h>

uint32_t platform_now_ms(void);         /* 単調増加のミリ秒 */
void platform_sleep_ms(uint32_t ms);
void platform_localtime(time_t t, struct tm *out);

/* 標準入力から 1 行読む（待たない）。読めたら true（改行は除く） */
#include <stdbool.h>
#include <stddef.h>
bool platform_read_stdin_line(char *buf, size_t size);

/* .wav を鳴らす（待たない）・止める。Linux は aplay、Windows は PlaySound。鳴らせなければ何もしない */
void platform_audio_play(const char *wav_path);
void platform_audio_stop(void);
/* 短い .wav を鳴らす（待たない。キーの音）。platform_audio_play とは別に鳴り、止める関数はない。
 * Linux は 1 回ごとに aplay を動かし、前の音と重なって鳴る（同時に 8 つまで。それより多ければ鳴らさない）。
 * Windows は PlaySound なので、前の音（platform_audio_play の音も）は止まる */
void platform_audio_click(const char *wav_path);

/* 子プロセスを動かして、その標準出力を読む（隠し機能の動画で、ffmpeg からコマを受け取る）。同時に 1 つだけ。
 * command はコマンドの 1 行（引数の空白は "…" で囲む）。動かせたら true */
bool platform_pipe_open(const char *command);
/* size バイトそろうまで待って読む。読めたバイト数を返す（子が終わった・失敗したときは size より少ない） */
size_t platform_pipe_read(void *buf, size_t size);
void platform_pipe_close(void);         /* 読むのをやめて、子を終わらせる */
/* コマンドを動かして、終わるまで待つ。終了コードを返す（動かせなければ −1） */
int platform_run_wait(const char *command);
/* 動いている実行ファイルのフルパス（わからなければ NULL）。隣のファイルを探すときと、自分を起動し直すときに使う */
const char *platform_exe_path(void);
/* 一時ファイルを置くフォルダ（Linux はメモリの上の /dev/shm、なければ /tmp。Windows は %TEMP%） */
const char *platform_temp_dir(void);

/* Windows だけ：tools/ の Python の道具（exe の 1 つ上のフォルダの tools/。build-windows/ から見て）を、
 * 待たずに動かす（PATH の python。出力は UI と同じ端末へ）。動かせたら true。
 * Linux（実機）では何もしない（systemd のユニットが動かす）で false */
bool platform_run_tool(const char *script, const char *args);

#endif /* SKJAR_PLATFORM_H */
