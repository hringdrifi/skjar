/* skjar-run の画面（LVGL）。中身は runner.c */
#ifndef SKJAR_RUN_VIEW_H
#define SKJAR_RUN_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "runner.h"

/* conf_path：最高点のファイル（NULL なら読み書きしない）。quit：Esc か、左上の × のボタンで呼ぶ */
void run_view_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void));

/* 定期的に呼ぶ（キーを読み、時間を進め、絵を動かす）。now_ms は lv_tick_get() と同じ時計 */
void run_view_poll(void);

/* 確認用：自動で走らせて ms だけ進める（--snapshot）。crash なら最後に当たって終わった画面にする */
void run_view_demo(uint32_t ms, bool crash);

/* 紹介の動画用（--record）。キー（keys_source.h の値）を押したことにする、時間を進めて描く、中身を見る */
void run_view_press(uint32_t key);
void run_view_step(uint32_t dt_ms);
const runner_t *run_view_game(void);

#endif /* SKJAR_RUN_VIEW_H */
