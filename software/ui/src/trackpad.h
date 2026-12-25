/*
 * トラックパッドの判定。触れている指の数と、その重心から、マウスの動きとボタンを作る。
 * LVGL にも OS にも依存しない（tests/trackpad_test.c で試す）。
 *
 *   1 本指で動かす          カーソルを動かす
 *   1 本指で叩く            左クリック
 *   叩いてすぐ触れて動かす  左ボタンを押したまま動かす（ドラッグ）
 *   2 本指で動かす          スクロール（指と同じ向きに中身が動く）
 *   2 本指の間を広げる・狭める  拡大・縮小（Ctrl を押したままホイールを回す）
 *   2 本指で叩く            右クリック
 *   3 本指で叩く            中クリック
 */
#ifndef SKJAR_TRACKPAD_H
#define SKJAR_TRACKPAD_H

#include <stdbool.h>
#include <stdint.h>

#define TRACKPAD_BTN_LEFT   0x01
#define TRACKPAD_BTN_RIGHT  0x02
#define TRACKPAD_BTN_MIDDLE 0x04

/* ある時点の、パッドに触れている指 */
typedef struct {
    int count;          /* 指の数（0 なら離れている） */
    float x, y;         /* 重心（画面の px） */
    float spread;       /* 2 本指のときの、指の間の距離（画面の px）。ほかの本数では見ない */
} trackpad_frame_t;

typedef struct {
    void (*pointer)(int dx, int dy, uint8_t buttons, void *user);  /* dx / dy は −127〜127 */
    void (*wheel)(int v, int h, void *user);                       /* v は正で上、h は正で右 */
    /* ピンチの間、Ctrl を押しておく（true）・離す（false）。ズームの量は wheel で出す（正で拡大）。
     * NULL なら、ピンチを見分けない（2 本指はいつもスクロール） */
    void (*zoom_key)(bool down, void *user);
    void *user;
} trackpad_output_t;

void trackpad_init(const trackpad_output_t *out);

/* 10 ms ごとくらいに呼ぶ */
void trackpad_update(const trackpad_frame_t *frame, uint32_t now_ms);

/* 画面の横の L / M / R ボタン（押している間ずっと立てる） */
void trackpad_set_side_buttons(uint8_t buttons);

/* スクロールの帯：1 本指で縦になぞるとスクロールする（2 本指のスクロールと同じ向き）。
 * touching は帯に指があるか、y はその位置（画面の px） */
void trackpad_strip_update(bool touching, float y);

/* 次に触れはじめる指は、もう動いている途中（タッチキーの上から滑ってきた指）：すぐ離しても、
 * 叩いた（クリック）とはみなさない */
void trackpad_continue_swipe(void);

/* ボタンをすべて離し、途中の判定を捨てる（タブを離れたときなど） */
void trackpad_reset(void);

#endif /* SKJAR_TRACKPAD_H */
