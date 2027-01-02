/*
 * タッチキーと Deck のボタンの「離したときに打つ」判定（System タブの Swipe to pad が Stay か Return のとき）。
 * LVGL にも OS にも依存しない（tests/keytap_test.c で試す）。
 *
 *   キーに触れて、動かさずに離す   そのキーを打つ（離したときに押して、すぐ離す）
 *   キーに触れたまま指を動かす     打たない。スワイプが始まったと知らせる（呼ぶ側が Pad タブへ移り、
 *                                  その指をそのままトラックパッドの指にする）
 *   動かさずに KEYTAP_HOLD_MS 載せ続ける   そこでキーを押し、指が離れるまで押したままにする（長押し。
 *                                  PC のキーリピートや、長押しで別の働きをするキーが使える）。
 *                                  長押しになったあとは、指を動かしてもスワイプにしない
 *
 * 長押しになるまでは何も送らないので、押し始めが KEYTAP_HOLD_MS 遅れる。
 * 指に番号はない（touch_source.h）ので、指はキーごとに見分ける：キーに触れた位置を覚え、そこからの
 * 動きを見る。触れていたキーから指が消えたとき、指の数が減っていれば離した、減っていなければ隣へ
 * 滑った（スワイプ）とみなす。
 */
#ifndef SKJAR_KEYTAP_H
#define SKJAR_KEYTAP_H

#include <stdbool.h>
#include <stdint.h>

#define KEYTAP_MAX_KEYS 64
#define KEYTAP_HOLD_MS  400     /* 動かさずにこれだけ載せ続けたら長押し（押しっぱなしにする） */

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

/* 出力先を決める。途中の判定は捨てる（Keys と Deck のタブを開くたびに、それぞれの出力先で呼ぶ） */
void keytap_init(const keytap_output_t *out);

/* 10 ms ごとくらいに呼ぶ。fingers はキーの上の指、contacts は画面に触れている指の総数（キーの外も含む）。
 * スワイプが始まったら true（載っていた指はすべて取り消してある。打ったキーは離してある） */
bool keytap_update(const keytap_finger_t *fingers, int count, int contacts, uint32_t now_ms);

/* 途中の判定を捨てる。打っている途中のキーは離す（タブを離れたときなど） */
void keytap_reset(void);

#endif /* SKJAR_KEYTAP_H */
