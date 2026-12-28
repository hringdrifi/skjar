/*
 * Widget strip の Muse：Meta の個人エージェント Muse に、声でひとこと頼み、返事の出だしを 1 行で見る。
 * 詳しいやり取りは、別アプリの skjar-muse（software/apps/muse/）で行う（「開く」）。
 *
 * つなぎ方も声の送り方も skjar-muse と同じで、そのコード（muse_link.c、voice.c など）をそのまま使う。
 * それらが呼ぶ画面の出来事（muse_view.h）を、ここでは帯の表示として受ける。
 * Keys タブの間、物理キーは PC につながっているので、文字では頼めない。
 */
#ifndef SKJAR_MUSE_STRIP_H
#define SKJAR_MUSE_STRIP_H

#include <stdbool.h>

#include "lvgl.h"

typedef struct {
    /* 帯のボタンを作る（widgets.c）。hold は、押している間だけ働くボタン：触れたとき・指が出入りしたときに
     * down = true、離したときに down = false。inside は、指がボタンの上にあるか */
    lv_obj_t *(*button)(lv_obj_t *parent, const char *text, int width, void (*cb)(void));
    lv_obj_t *(*hold_button)(lv_obj_t *parent, const char *text, int width, void (*hold)(bool down, bool inside));
    const lv_font_t *font;      /* 日本語のフォント。NULL なら、日本語は出せない */
    const char *bridge;         /* 橋渡しを起動するコマンド。NULL なら、つながない */
    void (*open_app)(void);     /* skjar-muse を開く。入っていなければ NULL */
} muse_strip_hooks_t;

void muse_strip_create(lv_obj_t *page, const muse_strip_hooks_t *hooks);

/* System タブで有効・無効にした。有効な間だけ、Muse につないでおく */
void muse_strip_enable(bool on);

#endif /* SKJAR_MUSE_STRIP_H */
