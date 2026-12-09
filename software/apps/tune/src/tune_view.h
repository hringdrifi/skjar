/*
 * skjar-tune の画面。1920 × 480 の横長を、ラックに積むオーディオ機器の前面パネルに見立てる：
 * 左に蛍光表示管（VFD）ふうの音名と周波数、真ん中に針のメーター（セント）、右に 3 つのランプ・基準の A4・入力のレベル。
 */
#ifndef SKJAR_TUNE_VIEW_H
#define SKJAR_TUNE_VIEW_H

#include <stdint.h>

#include "lvgl.h"
#include "pitch.h"

/* conf_path は基準の A4 を覚えるファイル（NULL なら読み書きしない）。quit は Esc や電源のボタンで呼ぶ */
void tune_view_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void));
/* 測った結果を渡す */
void tune_view_feed(const pitch_result_t *r);
/* 針とレベルを dt_ms 進める */
void tune_view_step(uint32_t dt_ms);
/* キーを読む */
void tune_view_poll(void);
/* 入力がないとき（マイクを開けない）に、表示の下に出す。NULL で消す */
void tune_view_set_status(const char *text);
/* 基準の A4（Hz） */
int tune_view_a4(void);

#endif /* SKJAR_TUNE_VIEW_H */
