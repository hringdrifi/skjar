/* skjar-term の画面：端末のセル（vt.h）を描き、キーを子のシェル（pty.h）に送る */
#ifndef SKJAR_TERM_VIEW_H
#define SKJAR_TERM_VIEW_H

#include <stdbool.h>
#include <stddef.h>

#include "lvgl.h"
#include "settings.h"

typedef struct {
    const char *shell;      /* 動かすコマンド。NULL ならユーザーのシェル */
    bool pick;              /* SSH の接続先を選ぶ画面から始める（hosts.h の一覧）。false なら shell をすぐ動かす */
    const char *ssh;        /* ssh のコマンド（NULL なら "ssh"） */
    const char *connect;    /* pick のとき、初めに繋ぐ所（--ssh）。NULL なら選ぶ画面を出す */
    const char *font;       /* 字のフォント（TTF）。NULL なら決まった場所を探す */
    int font_px;            /* 字の大きさ（行の高さの目安） */
    int scrollback;         /* 遡って見られる行の数 */
    look_t look;            /* 色（System タブの Look に合わせる） */
    bool demo;              /* 確認用：シェルを動かさず、term_view_feed で渡したものを出す */
    void (*quit)(void);
} term_options_t;

void term_view_create(lv_obj_t *screen, const term_options_t *opt);
/* 10 ms ごとに呼ぶ：キーを読み、シェルの出力を画面に入れて、変わった所を描き直す */
void term_view_poll(void);
/* 確認用：シェルの出力の代わりに渡す（--demo）か、シェルに打ったことにする（--type） */
void term_view_feed(const char *data, size_t len);
void term_view_type(const char *data, size_t len);
/* 確認用：見ている位置を lines 行だけ遡る */
void term_view_scroll(int lines);
void term_view_close(void);

#endif /* SKJAR_TERM_VIEW_H */
