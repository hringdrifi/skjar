/*
 * 物理キーの文字を読む（コンソールから起動するアプリ用。いまは打鍵練習の skjar-type
 * ＝ software/apps/type/src/practice.c）。
 *
 * skjar-type はコンソール（サイバーデッキモード）から起動するので、物理キーは HID over I²C で
 * CM0 の Linux に届いている（docs/protocol.md の 2 章）。
 *
 * Linux（fbdev）：キーボードの evdev（HID over I²C の物理キー。USB のキーボードがあればそれも）を開き、
 *   読んでいる間は EVIOCGRAB で独り占めする。こうしないと、打ったキーが起動元のシェル（tty1）にも
 *   たまり、アプリを終えたときにコマンドとして流れ込む。Ctrl+C や Ctrl+Alt+Del なども効かなくなる。
 *   文字にするのは US 配列で、Shift だけを見る。
 * それ以外（Windows、SDL）：窓に打ったキーを、LVGL のキーボードの入力から読む。
 */
#ifndef SKJAR_KEYS_SOURCE_H
#define SKJAR_KEYS_SOURCE_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* 文字（0x20〜0x7E）のほかに届くキー */
#define KEYS_BACKSPACE 0x08
#define KEYS_ENTER     0x0A
#define KEYS_ESC       0x1B
#define KEYS_LEFT      0x14
#define KEYS_RIGHT     0x13
/* keys_source_set_extended(true) のときだけ届くキー（skjar-agent 用） */
#define KEYS_TAB       0x09
#define KEYS_UP        0x11
#define KEYS_DOWN      0x12

typedef void (*keys_cb_t)(uint32_t key);

void keys_source_open(lv_display_t *disp, keys_cb_t cb);

/* 読み始める（true）・やめる（false）。やめている間に打ったキーは捨てる */
void keys_source_enable(bool on);

/* ↑ ↓ と Tab も渡す（初めは渡さない。skjar-type は、知らないキーを打ち間違いに数えるため） */
void keys_source_set_extended(bool on);

/* 定期的に呼ぶ（10 ms ごとくらい）。届いたキーを cb に渡す */
void keys_source_poll(void);

#endif /* SKJAR_KEYS_SOURCE_H */
