/*
 * タッチキーの「離したときに打つ」判定（System タブの Swipe to pad が Stay か Return のとき）。
 * LVGL にも OS にも依存しない（tests/keytap_test.c で試す）。
 *
 *   キーに触れて、動かさずに離す   そのキーを打つ（離したときに押して、すぐ離す）
 *   キーに触れたまま指を動かす     打たない。スワイプが始まったと知らせる（呼ぶ側が Pad タブへ移り、
 *                                  その指をそのままトラックパッドの指にする）
 *
 * 触れている間は何も送らないので、押し続け（リピート、長押しで別の働きをするキー）は使えない。
 * 指に番号はない（touch_source.h）ので、指はキーごとに見分ける：キーに触れた位置を覚え、そこからの
 * 動きを見る。触れていたキーから指が消えたとき、指の数が減っていれば離した、減っていなければ隣へ
 * 滑った（スワイプ）とみなす。
 */
#ifndef SKJAR_KEYTAP_H
#define SKJAR_KEYTAP_H

#include <stdbool.h>
#include <stdint.h>

#define KEYTAP_MAX_KEYS 32

typedef struct {
    void (*key)(int index, bool down, void *user);      /* キーを押した・離した（RP2040 へ送る） */
    void (*held)(int index, bool held, void *user);     /* 指が載っている（見た目だけ。まだ打っていない） */
    void *user;
} keytap_output_t;

/* キーの上にある指 1 本（キーの外の指は渡さない） */
typedef struct {
    int key;        /* キーの番号（0 〜 KEYTAP_MAX_KEYS − 1） */
    int x, y;       /* 画面の px */
} keytap_finger_t;

void keytap_init(const keytap_output_t *out);

/* 10 ms ごとくらいに呼ぶ。fingers はキーの上の指、contacts は画面に触れている指の総数（キーの外も含む）。
 * スワイプが始まったら true（載っていた指はすべて取り消してある。打ったキーは離してある） */
bool keytap_update(const keytap_finger_t *fingers, int count, int contacts, uint32_t now_ms);

/* 途中の判定を捨てる。打っている途中のキーは離す（タブを離れたときなど） */
void keytap_reset(void);

#endif /* SKJAR_KEYTAP_H */
