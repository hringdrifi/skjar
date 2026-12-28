/*
 * 道の線を描く（skjar-muse 用）。画面の上の細い帯に、うねる 1 本の線と、点と、作業の印を描く。
 *
 * 線の形は画面の位置で決まる（点が左へ流れても、うねりは動かない）。揺れるのは、最後の点から先端までだけ。
 * 帯は不透明な 1 枚の絵で、揺れている間はその区間だけを描き直す（CM0 で軽くするため）。
 */
#ifndef SKJAR_MUSE_STROKE_H
#define SKJAR_MUSE_STROKE_H

#include <stdbool.h>

#include "lvgl.h"

#define STROKE_H    124     /* 帯の高さ */
#define STROKE_Y    84      /* 線の中心 */

typedef struct {
    float x;
    float radius;
    lv_color_t color;
} stroke_dot_t;

typedef struct {
    float end;                  /* 線の右の端 */
    float sway_from, sway_to;   /* 揺れる区間 */
    float sway;                 /* 揺れの強さ（0〜1） */
    const stroke_dot_t *dots;
    int dot_count;
} stroke_scene_t;

lv_obj_t *stroke_create(lv_obj_t *parent, int width, lv_color_t line, lv_color_t background);

void stroke_set_color(lv_color_t line);

/* 揺れの幅（px）と速さ（1 秒に進む位相） */
void stroke_set_sway(float amplitude, float speed);

/* 時刻を進める（秒） */
void stroke_advance(float seconds);

/* 描き直す。sway_only なら揺れる区間だけ */
void stroke_draw(const stroke_scene_t *scene, bool sway_only);

#endif /* SKJAR_MUSE_STROKE_H */
