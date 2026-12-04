/*
 * 打鍵練習のアプリ（skjar-type）の画面。決まった時間、流れてくる英単語を物理キーで打ち、WPM と
 * 正確さを出す（採点は typetest.h、キーは keys_source.h、起動は type_main.c）。
 *
 * 文章はワープロのように、左から右へ打ち、行の終わりで次の行に折り返す（見えるのは 3 行）。
 * 打った文字は白（間違いは赤）、これから打つ文字は灰色。打つ位置は、次の文字に重ねた四角。
 * 時間が来たら、文章の場所に速さのグラフを出す。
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

/* 確認用と録画（type_main.c の --snapshot と --record）：キーを打ったことにする。"next" は次の文字を
 * 正しく、"miss" は間違えて打つ。"bs" は Backspace、"new" は Enter（新しい文章）、"left" / "right" は
 * ← →（時間を選ぶ）、"finish" は時間切れまで時計を進める */
void practice_demo_key(const char *what);
/* 録画から：次に打つ文字（文章を打ち切っていれば 0） */
char practice_demo_next_char(void);

#endif /* SKJAR_PRACTICE_H */
