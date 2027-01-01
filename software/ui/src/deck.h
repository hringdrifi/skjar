/*
 * Deck タブ：Stream Deck のようなボタンの並び。PC の Bitfocus Companion のボタンを、画面のタッチで押す。
 *
 * PC とは、RP2040 が中継する行（`$SK,DK,...`。software/deck/protocol.md）で話す。相手は PC のブリッジ
 * （software/deck/bridge/）。ほかのタブを開いている間もつないだままにして、画像を受け取っておく。
 *   deck.c       設定、機器の id、組み立て
 *   deck_view.c  画面        deck_model.c  ボタンの状態と、画像の取り寄せ
 *   deck_proto.c 通信の保証  deck_cache.c  画像の置き場（メモリと SD カード）    wifi_fetch.c  Wi-Fi で画像を取る
 *
 * 設定：ui.conf の隣の deck.conf（1 行に 1 つ、`名前=値`。なくてよい）
 *   cols=12、rows=2：ボタンの並び。cache_mb=64：SD カードに置く画像の上限（0 なら置かない）
 *   wifi_addr=<IPv4>/<プレフィックス長>：確認用。自分の Wi-Fi のアドレスを調べる代わりに使う
 */
#ifndef SKJAR_DECK_H
#define SKJAR_DECK_H

#include <stdint.h>

#include "deck_view.h"
#include "lvgl.h"
#include "settings.h"

/* パネルを作って返す（settings_load と link_open のあと） */
lv_obj_t *deck_create(lv_obj_t *parent, int w, int h, const deck_hooks_t *hooks);
void deck_receive(const char *body, uint32_t now_ms);   /* link の deck から */
void deck_poll(uint32_t now_ms);                        /* 10 ms ごと */
void deck_set_look(look_t look);
void deck_release(void);        /* 押しているボタンを離す（タブを替えた、画面を消した） */
void deck_shutdown(void);

#endif /* SKJAR_DECK_H */
