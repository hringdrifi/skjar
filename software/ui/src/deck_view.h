/*
 * Deck タブの画面：上の帯にページの切り替え、つながりと同期の様子、その下にボタンの並び。
 */
#ifndef SKJAR_DECK_VIEW_H
#define SKJAR_DECK_VIEW_H

#include "lvgl.h"
#include "settings.h"

typedef struct {
    /* ほかのタブと同じ見た目の、押すと動くボタンを作る（ui.c） */
    lv_obj_t *(*button)(lv_obj_t *parent, const char *label, lv_event_cb_t clicked);
    /* 日本語のフォント（なければ NULL）。ASCII でない字が届いたときに、初めて呼ぶ */
    const lv_font_t *(*font)(void);
} deck_hooks_t;

/* この大きさのパネルと列・段のときの、ボタンの画像の 1 辺（px） */
int deck_view_image_px(int w, int h, int cols, int rows);

lv_obj_t *deck_view_create(lv_obj_t *parent, int w, int h, int cols, int rows, const deck_hooks_t *hooks);
void deck_view_set_look(look_t look);
void deck_view_release(void);

/* 指の扱いは、Keys タブと同じく ui.c が決める */
int deck_view_key_at(int x, int y);             /* 画面の px から、ボタンの番号。並びの外なら -1 */
void deck_view_touch(int key, bool on);         /* 指が載った・離れた（まだ押さない） */
void deck_view_press(int key, bool down);       /* 押した・離した。載ったときに使えなかったボタンは押さない */

/* deck_model.h の deck_model_callbacks_t に渡す */
void deck_view_button(int key);
void deck_view_status(void);

#endif /* SKJAR_DECK_VIEW_H */
