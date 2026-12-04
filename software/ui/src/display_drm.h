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

/* 画面を手放す（コンソールの表示に戻る）。終わるときに、仮想端末を文字のモードに戻す前に呼ぶ */
void display_drm_close(void);

#endif /* DISPLAY_DRM_H */
