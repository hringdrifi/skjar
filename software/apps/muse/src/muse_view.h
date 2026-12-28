/*
 * skjar-muse の画面「一筆の道」。会話が 1 本の線に沿って左から右へ進む。
 *
 *   線：依頼 1 つが 1 つの点。作業中は、最後の点から先端までだけが揺れる。承認を求められると、線が
 *       コマンドを囲む枠になる。
 *   答え：今見ている点のものだけを開き、縦に送って読む。過去の点は、依頼と結果の 2 行に縮む。
 *
 * キー：
 *   文字、Backspace  下の欄に打つ。Enter 送る。Ctrl+Space 日本語入力（muse_ime.h）
 *   Shift+Tab、Tab   前の点、次の点（欄に文字があっても効く）
 *   欄が空のとき     Space 答えの続き（最後まで行ったら先頭）、Enter 広げる・戻す、
 *                    ` 広げていれば戻る・作業中なら止める
 *   Esc              広げていれば戻る → 作業中なら止める → 欄に文字があれば消す → 終わる
 *   左上の ×（タッチ）  広げていれば戻る、そうでなければ終わる
 *   承認             Y 許可、S このセッションでは聞かない、N 拒否
 *   Ctrl＋N          デモの続き（--demo のときだけ。demo.c）
 *   Ctrl＋矢印       線の揺れを変える（↑ ↓ 幅、← → 速さ）。値は右下に出る
 * SKJÁR の物理キーでは、矢印と Esc は別のレイヤーにある（左のスペースを押しながら）。それがなくても使える
 * ように上の割り当てにしてあり、矢印（← → 前後の点、↑ ↓ 答えを送る）と Esc も同じように効く。
 */
#ifndef SKJAR_MUSE_VIEW_H
#define SKJAR_MUSE_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "road.h"

/* 画面からの頼みごと */
typedef struct {
    bool (*send)(const char *text);         /* 送れなければ false（欄の文は残る） */
    void (*approve)(const char *decision);  /* allow / allow_session / deny */
    void (*interrupt)(void);
    void (*next)(void);                     /* デモの続き。NULL なら本物につなぐ */
    void (*quit)(void);
} muse_actions_t;

void muse_view_create(lv_obj_t *screen, const char *font_path, const muse_actions_t *actions,
                      float sway, float speed);
void muse_view_poll(void);          /* 10 ms ごとくらいに呼ぶ */
void muse_view_key(uint32_t key);

/* 届いた出来事 */
void muse_view_turn_start(const char *request);
void muse_view_incoming(const char *request);   /* Muse からの声かけや、スマホで頼んだこと */
void muse_view_online(bool online, const char *reason);
void muse_view_status(const char *text);        /* いま何をしているか（1 行） */
void muse_view_text(const char *delta);
void muse_view_text_end(void);
void muse_view_text_clear(void);
void muse_view_edit(const char *path, int added, int removed, bool ok);
void muse_view_command(const char *command, bool ok);
void muse_view_approval(const char *title, const char *detail, bool can_session);
void muse_view_approval_done(void);
void muse_view_turn_end(road_state_t state, const char *error);

#endif /* SKJAR_MUSE_VIEW_H */
