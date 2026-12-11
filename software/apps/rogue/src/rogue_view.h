/*
 * skjar-rogue の画面（1920 × 480）。左に状態と持ち物、右に地図。説明は rogue_view.c。
 */
#ifndef ROGUE_VIEW_H
#define ROGUE_VIEW_H

#include <stdint.h>

#include "lvgl.h"

/* conf_path：最高点のファイル（NULL なら読み書きしない）。quit：Esc や × のボタンで終わるとき */
void rogue_view_create(lv_obj_t *screen, const char *conf_path, uint32_t seed, void (*quit)(void));

/* 16 ms ごとに呼ぶ（キーを読み、40 ms ごとに地図を描き直す） */
void rogue_view_poll(void);

/* 確認用（--snapshot）：depth 階まで降りてから steps 手でたらめに歩き、少し時間を進めて描く */
void rogue_view_demo(int depth, int steps);

/* 確認用（--keys）：キーを 1 つ押したことにして、0.3 秒ぶん描き進める */
void rogue_view_press(uint32_t key);

#endif /* ROGUE_VIEW_H */
