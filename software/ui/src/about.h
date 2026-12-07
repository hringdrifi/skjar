/*
 * 「Regulatory & licenses」の画面（lv_layer_top に全画面で重ねる）。
 *
 *   左：技適の電磁的表示（電波法 第 38 条の 7 第 2 項、特定無線設備の技術基準適合証明等に関する規則
 *       第 20 条第 2 項第 2 号）。内蔵する CM0 の技適マーク（様式第 7 号）、記号 R と工事設計認証番号
 *   右：ライセンスと出典の一覧。項目を選ぶと、その本文（原文）を出す
 *
 * System タブのボタンと、「PC につないで」のお知らせのボタンから開く。決めた理由は
 * docs/design-decisions.md の 4 章「技適の表示とライセンスの表示」。
 */
#ifndef SKJAR_ABOUT_H
#define SKJAR_ABOUT_H

#include <stdbool.h>

#include "lvgl.h"
#include "settings.h"

/* 画面を作る（隠しておく）。style_button はボタンの見た目を揃える（ui.c の press_look） */
void about_create(void (*style_button)(lv_obj_t *button));

void about_open(void);
bool about_is_open(void);

/* 見た目（System タブの Look）が変わった：地と、項目のボタンの色を合わせる */
void about_set_look(look_t look);

#endif /* SKJAR_ABOUT_H */
