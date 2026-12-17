/* skjar-cave の画面（LVGL）。中身は cave.c */
#ifndef SKJAR_CAVE_VIEW_H
#define SKJAR_CAVE_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* conf_path：最高点のファイル（NULL なら読み書きしない）。quit：Esc か、左上の × のボタンで呼ぶ */
void cave_view_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void));

/* 定期的に呼ぶ（キーを読み、時間を進め、描き直すところを知らせる） */
void cave_view_poll(void);

/* 確認用：自動で ms だけ進める（--snapshot）。crash なら、そのあと当たって終わった画面にする */
void cave_view_demo(uint32_t ms, bool crash);

#endif /* SKJAR_CAVE_VIEW_H */
