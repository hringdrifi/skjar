/*
 * 打鍵練習のアプリ（skjar-type）の画面。決まった時間、流れてくる英単語を物理キーで打ち、WPM と
 * 正確さを出す（採点は typetest.h、キーは keys_source.h、起動は type_main.c）。
 *
 * 画面が横に長い（1920 × 480）ので、文章は 1 行の帯にして流す：打つ位置（縦の線）は真ん中から
 * 動かず、打つたびに文章が左へ進む。線の左が打った文字（間違いは赤）、右がこれから打つ文字。
 *
 * キー：文字と Backspace（1 文字戻る）、Enter（新しい文章）、← →（時間を選ぶ）、Esc（終わる）。
 * 画面のボタンでも同じことができる。
 *
 * 選んだ時間と最高の WPM は、conf_path のファイル（1 行に 1 つ、`名前=値`）に覚える。
 */
#ifndef SKJAR_PRACTICE_H
#define SKJAR_PRACTICE_H

#include <stdbool.h>

#include "lvgl.h"

/* 画面（1920 × 480）いっぱいに作る。conf_path が NULL なら覚えない。quit は Esc と Quit のボタンで呼ぶ */
void practice_create(lv_obj_t *screen, const char *conf_path, void (*quit)(void));

/* 定期的に呼ぶ（10 ms ごとくらい） */
void practice_poll(void);

/* 確認用（type_main.c の --snapshot）：キーを打ったことにする。"next" は次の文字を正しく、"miss" は
 * 間違えて打つ。"bs" は Backspace、"new" は Enter（新しい文章）、"finish" は時間切れまで時計を進める */
void practice_demo_key(const char *what);

#endif /* SKJAR_PRACTICE_H */
