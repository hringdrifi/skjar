/*
 * 画面の背景の画像（試し）。ボタンやパネルを半透明にして、背景が透けて見えるようにする。
 *
 * 画像は、PNG のファイルを渡せばそれを使い（1920 × 480 が描き換えが軽い。ほかの大きさは画面を覆う
 * ように拡大・縮小する）、渡さなければ「オーロラ」風の絵を起動時にプログラムで描く。
 * Steam、Sport、Cyber、Term（skin.h）の背景は、歯車の絵、カーボン織りの絵、ネオンの格子の絵、走査線の入った CRT の地。初めて出すときに
 * プログラムで描く。
 */
#ifndef SKJAR_BACKGROUND_H
#define SKJAR_BACKGROUND_H

#include <stdbool.h>

#include "lvgl.h"

/* 背景の画像を、screen の一番奥に作る（初めは隠しておく）。png_path が NULL ならオーロラを描く */
void background_create(lv_obj_t *screen, const char *png_path);

typedef enum {
    BACKGROUND_NONE = 0,    /* 出さない */
    BACKGROUND_PICTURE,     /* PNG か、オーロラ */
    BACKGROUND_STEAM,       /* 歯車 */
    BACKGROUND_SPORT,       /* カーボン織り */
    BACKGROUND_CYBER,       /* ネオンの格子と走査線 */
    BACKGROUND_TERM,        /* CRT の地と走査線 */
} background_kind_t;

/* 背景を選ぶ（出さない・替える） */
void background_show(background_kind_t kind);

#endif /* SKJAR_BACKGROUND_H */
