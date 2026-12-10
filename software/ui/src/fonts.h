/*
 * UI の字（14、20、28、40 px）。普段は Montserrat。見た目 Term（skin.h）の間は、LVGL に入っている
 * ドットのフォント unscii_8（8 × 8 px）を拡大したものにする。縦長の字（昔の端末の字）にするため、横は縦より
 * 小さい倍率にする。1 字の幅 × 高さ：
 *   14 → 8 × 16   20 → 12 × 16   28 → 16 × 24   40 → 24 × 32
 * unscii にない字（LV_SYMBOL_... のアイコン）は、同じ大きさの Montserrat で描く。
 *
 * 部品に付ける字は、lv_font_montserrat_N の代わりに ui_font_N を使う。ui_font_N は中身を入れ替えられる
 * フォントなので、字を替えるときに部品を 1 つずつ付け直さなくてよい（あとから作った部品もいまの字になる）。
 * 行の高さとベースラインは、どちらの字でも Montserrat と同じにしておく（割り付けが変わらないように）。
 */
#ifndef SKJAR_FONTS_H
#define SKJAR_FONTS_H

#include <stdbool.h>

#include "lvgl.h"

extern lv_font_t ui_font_14, ui_font_20, ui_font_28, ui_font_40;

/* 画面を作る前に呼ぶ（中身を Montserrat にする） */
void fonts_init(void);

/* ドットの字にする・Montserrat に戻す。作ってある部品も描き直す */
void fonts_set_pixel(bool pixel);

#endif /* SKJAR_FONTS_H */
