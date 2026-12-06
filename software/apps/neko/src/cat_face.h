/*
 * 猫の顔を ARGB8888 の画素に描く（LVGL を使わない。小さなアンチエイリアス付きの塗り）。
 *
 * 顔は cat_face_t の値で決まる。cat_face_random は、前と違う顔を決める（毛の色、目、口、首の傾き…）。
 * 威嚇の顔（hiss）は、同じ毛の色のまま、耳を伏せ、目を吊り上げ、牙をむく。
 */
#ifndef SKJAR_CAT_FACE_H
#define SKJAR_CAT_FACE_H

#include <stdbool.h>
#include <stdint.h>

#define CAT_FACE_SIZE 440       /* 描く大きさ（正方形、画素） */

typedef enum {
    CAT_EYES_OPEN = 0,          /* 丸い目と瞳 */
    CAT_EYES_HAPPY,             /* ^ ^ */
    CAT_EYES_WINK,              /* 片目をつぶる */
    CAT_EYES_CONTENT,           /* 細めた目（うっとり） */
    CAT_EYES_SPARKLE,           /* 大きな瞳とハイライト */
    CAT_EYES_COUNT
} cat_eyes_t;

typedef struct {
    int fur;                    /* 毛の色（cat_face.c の表の番号） */
    int eyes;                   /* cat_eyes_t */
    int iris;                   /* 目の色の番号 */
    float pupil;                /* 瞳の太さ（0〜1） */
    float tilt;                 /* 首の傾き（度） */
    float mouth;                /* 口の開き（0：閉じて ω だけ 〜 1：大きく） */
    bool blush;                 /* ほっぺの赤み */
    bool hiss;                  /* 威嚇の顔 */
} cat_face_t;

/* 前の顔（prev。NULL でもよい）と違う、ふつうの顔を決める。rng は乱数の状態 */
void cat_face_random(cat_face_t *out, const cat_face_t *prev, uint32_t *rng);

/* 威嚇の顔にする（毛の色は base のまま） */
void cat_face_hiss(cat_face_t *out, const cat_face_t *base, uint32_t *rng);

/* px（CAT_FACE_SIZE × CAT_FACE_SIZE、1 画素 4 バイトで B G R A の順、行の間隔 stride バイト）に描く。
 * 背景は透明にする */
void cat_face_draw(const cat_face_t *face, uint8_t *px, int stride);

#endif /* SKJAR_CAT_FACE_H */
