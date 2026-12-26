/*
 * 実機の描画先：DRM / KMS に、バッファを 2 枚持ってページフリップで出す（ティアリングしない）。
 *
 * フレームバッファ（/dev/fb0）は、表示中のバッファにそのまま書くので、パネルの走査と書き込みが重なると
 * 絵が途中で切れて見える（全面が毎コマ変わる動画で目立つ）。ここでは、表示していないほうのバッファに書き、
 * 垂直帰線のときに入れ替える。
 */
#ifndef DISPLAY_DRM_H
#define DISPLAY_DRM_H

#include <stdbool.h>

#include "lvgl.h"

/* card は /dev/dri/card0 など。NULL なら、画面のつながっているものを探す。
 * 使えなければ NULL（理由は stderr に出す）。呼ぶ側はフレームバッファに描く */
lv_display_t *display_drm_create(const char *card);

/* パネルの表示を止める（false）・戻す（true）。DRM を使っていなければ false */
bool display_drm_power(bool on);

/* 動画を、LVGL の画面の手前に、全画面で出す（表示回路のオーバーレイのプレーン。拡大は表示回路がする）。
 * コマは XRGB8888、すき間なしで、パネルの向き（回したあと）の w × h。画面いっぱいに伸ばす。
 * 使えなければ open が false（理由は stderr に出す）。呼ぶ側は LVGL で描く */
bool display_drm_video_open(uint32_t w, uint32_t h);
bool display_drm_video_show(const uint8_t *pixels);
void display_drm_video_close(void);

/* 画面を手放す（コンソールの表示に戻る）。終わるときに、仮想端末を文字のモードに戻す前に呼ぶ */
void display_drm_close(void);

#endif /* DISPLAY_DRM_H */
