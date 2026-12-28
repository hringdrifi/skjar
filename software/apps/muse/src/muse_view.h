/*
 * skjar-muse の画面「一筆の道」。会話が 1 本の線に沿って左から右へ進む。
 *
 *   線：依頼 1 つが 1 つの点。作業中は、最後の点から先端までだけが揺れる。承認を求められると、線が
 *       コマンドを囲む枠になる。
 *   答え：今見ている点のものだけを開き、縦に送って読む。過去の点は、依頼と結果の 2 行に縮む。
 *
 * キー：
 *   文字、Backspace  下の欄に打つ。Enter 送る。Ctrl+Space 日本語入力（muse_ime.h）
 *   「話す」         押している間だけ録音し、離すと送る。指を外へずらして離すと、やめる
 *   Ctrl+T           話し始める。もう一度か Enter で送り、` か Esc でやめる（離したことが分からないため）
 *   Shift+Tab、Tab   前の点、次の点（欄に文字があっても効く）
 *   欄が空のとき     Space 答えの続き（最後まで行ったら先頭）、Enter 広げる・戻す、
 *                    ` 広げていれば戻る・作業中なら止める
 *   Esc              広げていれば戻る → 作業中なら止める → 欄に文字があれば消す → 終わる
 *   左右のドラッグ    点を指で送る。離すと、いちばん近い点がいつもの位置に吸い付く（はじくと、次の点へ）
 *   Ctrl+S           次のタブ（メイン、サイド 1、…）へ。右上のタブに触れても移る
 *   Ctrl+N、＋       新しいサイドチャット
 *   タブの長押し     「名前を変える」と「外す」を出す。Ctrl+R 名前を変える、Ctrl+D 外す（確認のあと Enter か Y）
 *   左上の ×（タッチ）  広げていれば戻る、そうでなければ終わる
 *   承認             Y 許可、S このセッションでは聞かない、N 拒否
 *   Ctrl＋N          --demo のときは、デモの続き（demo.c）
 *   Ctrl＋矢印       線の揺れを変える（↑ ↓ 幅、← → 速さ）。値は右下に出る
 * SKJÁR の物理キーでは、矢印と Esc は別のレイヤーにある（左のスペースを押しながら）。それがなくても使える
 * ように上の割り当てにしてあり、矢印（← → 前後の点、↑ ↓ 答えを送る）と Esc も同じように効く。
 */
#ifndef SKJAR_MUSE_VIEW_H
#define SKJAR_MUSE_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "muse_link.h"
#include "road.h"

/* 画面からの頼みごと */
typedef struct {
    bool (*send)(const char *text);         /* 送れなければ false（欄の文は残る） */
    void (*approve)(const char *decision);  /* allow / allow_session / deny */
    void (*interrupt)(void);
    bool (*talk)(void);                     /* 話し始める。NULL なら「話す」を出さない */
    void (*talk_end)(bool send);
    void (*older)(void);                    /* いちばん前の点に近づいた。続きを読む */
    bool (*chat)(int number);               /* 会話を替える（muse_link_chat）。NULL ならタブを出さない */
    bool (*rename)(int number, const char *name);
    bool (*forget)(int number);             /* サイドをタブから外す */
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
void muse_view_past(const char *request, const char *answer, bool spoken);  /* 開く前の会話。左の端に足す */
typedef enum { OLDER_IDLE, OLDER_READING, OLDER_FAILED, OLDER_END, OLDER_HIDDEN } older_t;
void muse_view_older(older_t state);            /* もっと前の会話を読んでいるか、もう無いか */
void muse_view_chat(int number);                /* 会話が替わった。画面を空にして、線の色を替える。メインは 0 */
void muse_view_chats(const char *sides);        /* タブに並べるサイド。「番号 名前」を 0x1E で区切る */
void muse_view_spoken(void);                    /* 最後の点に、声の印を付ける */
void muse_view_request(const char *request);    /* 最後に声で頼んだ点の依頼を入れ替える */
void muse_view_talk(bool on, bool hearing, float level, int seconds);   /* 録音中。level は 0〜1 */
/* 答えの選択肢（0x1E で区切る）。空なら、もう答えた */
void muse_view_options(const char *labels);
void muse_view_notice(const char *text);        /* 右下に、次に表示が変わるまで出す */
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
