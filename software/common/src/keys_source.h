/*
 * 物理キーの文字を読む（コンソールから起動するアプリ用。打鍵練習の skjar-type、skjar-agent、
 * ワープロの skjar-write など）。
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

/* keys_source_set_editor(true) のときだけ届くキー（skjar-write 用） */
#define KEYS_HOME      0x01
#define KEYS_END       0x02
#define KEYS_PGUP      0x03
#define KEYS_PGDN      0x04
#define KEYS_DELETE    0x7F
/* keys_source_set_editor(true) のとき、キーに重ねて届く修飾キー（下の 16 ビットがキー）。
 *   文字でないキー（矢印、Home、Enter など）：押されている Shift と Ctrl が付く。
 *   文字のキー：Ctrl を押していなければ、Shift を反映した文字だけが届く（KEYS_SHIFT は付かない）。
 *     Ctrl を押していれば、Shift なしの文字（英字は小文字）に KEYS_CTRL（と KEYS_SHIFT）が付く */
#define KEYS_SHIFT     0x10000u
#define KEYS_CTRL      0x20000u
#define KEYS_KEY(k)    ((k) & 0xFFFFu)

typedef void (*keys_cb_t)(uint32_t key);

void keys_source_open(lv_display_t *disp, keys_cb_t cb);

/* 読み始める（true）・やめる（false）。やめている間に打ったキーは捨てる */
void keys_source_enable(bool on);

/* ↑ ↓ と Tab も渡す（初めは渡さない。skjar-type は、知らないキーを打ち間違いに数えるため） */
void keys_source_set_extended(bool on);

/* 文章を編集するアプリ用（初めは切）。入れると、↑ ↓ Tab に加えて Home・End・PageUp・PageDown・Delete と、
 * 修飾キー（KEYS_SHIFT、KEYS_CTRL）が届き、押しっぱなしの繰り返しがどのキーでも届く。
 * Windows の窓では、Ctrl ＋ 英字はキーの状態を見て拾う（窓が前に出ているときだけ）。
 * SDL の窓では、修飾キーは届かない */
void keys_source_set_editor(bool on);
/* evdev の編集モードでも Backspace 以外は長押しを繰り返さない（Agent の確定と送信）。 */
void keys_source_suppress_repeat(bool on);

/* 定期的に呼ぶ（10 ms ごとくらい）。届いたキーを cb に渡す */
void keys_source_poll(void);

/* 指定した小文字の英字か空白が押されている間、並び順のビットを立てる。最大32文字。 */
uint32_t keys_source_held(const char *letters);

#endif /* SKJAR_KEYS_SOURCE_H */
