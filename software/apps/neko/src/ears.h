/*
 * 子猫の耳：マイクの音（48 kHz・16 ビット・モノラル）から、呼ぶ声・手を叩く音・大きな音を聞き分ける
 * （LVGL もマイクも使わない。neko_main.c が common/src/mic.c で読んだ音を渡す）。
 *
 * 10 ms ごとに音の大きさ（dBFS）を測り、まわりの静かなときの大きさ（床）をゆっくり追う。
 * - 大きな音（EARS_LOUD）：床より 20 dB 以上大きく、loud_dbfs（初期値 −28 dBFS。マイク ICS-43434 で
 *   およそ 92 dB SPL）を超えた。声でも手でも物音でも。
 * - 手を叩く音（EARS_CLAP）：30 ms 前より 18 dB 以上急に大きくなり、120 ms のうちに 15 dB 下がった、短く鋭い音。
 *   キーを打った前後（ears_key）の音は、キーの音として聞かない。
 * - 呼ぶ声（EARS_CALL）：声の高さ（80〜800 Hz）の繰り返しがある音が、合わせて 200 ms 続いた。
 *   一続きの声で 1 回だけ（300 ms 静かになるまで次はない）。
 * 子猫が自分で鳴いている間（ears_deaf）は、何も聞かない（スピーカーの音をマイクが拾うため）。
 */
#ifndef SKJAR_EARS_H
#define SKJAR_EARS_H

#include <stdint.h>

#define EARS_RATE 48000
#define EARS_LOUD_DBFS_DEFAULT (-28.0f)

typedef enum {
    EARS_NONE,
    EARS_CALL,      /* 呼ぶ声 */
    EARS_CLAP,      /* 手を叩く音 */
    EARS_LOUD,      /* 大きな音 */
} ears_event_t;

void ears_reset(float loud_dbfs);
/* サンプルを渡す。now_ms はいちばん後ろのサンプルの時刻。この間に聞いたうち、
 * いちばん強いもの（LOUD ＞ CLAP ＞ CALL）を返す */
ears_event_t ears_feed(const int16_t *samples, int count, uint32_t now_ms);
/* キーが押された（その前後の短い音は、キーの音として聞かない） */
void ears_key(uint32_t now_ms);
/* now_ms から ms の間、何も聞かない（子猫が鳴いている） */
void ears_deaf(uint32_t now_ms, uint32_t ms);

/* 確認用：いまの大きさ・床（dBFS）と、声らしさ（0〜1） */
void ears_levels(float *level_db, float *floor_db, float *voicing);

const char *ears_event_name(ears_event_t e);

#endif /* SKJAR_EARS_H */
