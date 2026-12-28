/*
 * 入力欄の日本語入力（ローマ字 → かな → 漢字）。変換は Write と同じ skjar-ime（実機では Anthy、
 * なければ SKK の辞書、それもなければかなだけ）。
 *
 *   Ctrl+Space、Ctrl+J、欄の左の「A / あ」  英数と日本語を切り替える
 *   かなを打っているとき  Space 変換、Enter 確定、Ctrl+K カタカナで確定、Esc 取り消し
 *   候補を選んでいるとき  Space（↓）次の候補、↑ 前の候補、1〜9 か候補に触れる：選ぶ、
 *                         Tab / Shift+Tab（→ ←）文節を移る、Shift+← → か「縮める」「伸ばす」：区切りを変える、
 *                         Enter 確定、` か Backspace か Esc：かなに戻る
 */
#ifndef SKJAR_MUSE_IME_H
#define SKJAR_MUSE_IME_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* 欄の左に切り替えのボタン、foot_y のすぐ上に候補の列を作る。changed は、表示が変わるたびに呼ぶ */
void muse_ime_create(lv_obj_t *screen, lv_obj_t *input, const lv_font_t *font, int x, int foot_y, int width,
                     void (*changed)(void));
bool muse_ime_key(uint32_t key);        /* 使ったキーなら true */
bool muse_ime_composing(void);          /* 確定していない字がある */
const char *muse_ime_hint(void);        /* いま使えるキー。確定していない字がなければ NULL */
void muse_ime_close(void);              /* 覚えた候補を書く */

#endif /* SKJAR_MUSE_IME_H */
