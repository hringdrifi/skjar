/*
 * skjar-noise の画面（1920 × 480 の横長）。
 *
 * 左：今のレベル（7 セグメント風の大きな数字）、重みと時間の重み、バーのメーター（20〜120 dB）とピークの印、
 *     切り替えのボタン（重み、Fast / Slow、リセット）。
 * 右：直近 2 分のグラフ（0.5 秒ごとの Leq）と、MAX・MIN・Leq・測った時間、レベルの目安。
 *
 * キー：W で重み（A → C → Z）、T で時間の重み（Fast ⇄ Slow）、R か Space でリセット、Esc で終わる。
 * 測るのは level.c。音を読むのは呼ぶ側（noise_main.c）で、この画面は level_t を見るだけ。
 */
#ifndef SKJAR_NOISE_VIEW_H
#define SKJAR_NOISE_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "level.h"
#include "lvgl.h"

void noise_view_create(lv_obj_t *screen, level_t *lv, void (*quit_cb)(void));
/* マイクが読めているか（読めなければ数字を消し、そう書く） */
void noise_view_set_mic(bool ok);
/* 時間を進める（now_ms は呼ぶ側の時計）。表示は 0.1 秒ごと、グラフは 0.5 秒ごとに 1 点 */
void noise_view_tick(uint32_t now_ms);
/* キーを読む（10〜20 ms ごと） */
void noise_view_poll(void);

#endif /* SKJAR_NOISE_VIEW_H */
