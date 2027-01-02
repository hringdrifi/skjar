/* タッチ UI の画面（1920 × 480 の横長） */
#ifndef SKJAR_UI_H
#define SKJAR_UI_H

#include <stdbool.h>

#include "applist.h"
#include "link.h"

typedef struct {
    void (*poweroff)(void);     /* 電源を切るボタンと、RP2040 からの SHUTDOWN */
    void (*open_console)(void); /* サイバーデッキモードへ：UI を閉じて、コンソールに戻る */
    void (*screen_power)(bool on);  /* パネルの表示を止める（false）・戻す（true）。NULL なら何もしない */
    const char *background_png;     /* 背景の画像（PNG）。NULL なら描いた絵を使う（background.h） */
    const char *movie_path;         /* 隠し機能の動画（mp4 など。movie.h） */
    const char *font_path;          /* 日本語のフォント（ニュースの電光掲示板）。NULL なら探す（widgets.h） */
    /* Apps タブ：一覧（applist.h）と、叩かれたアプリを動かす関数（UI を手放してアプリを動かし、終わったら
     * UI を起動し直す。main.c）。apps_dir は一覧を読んだフォルダ（1 つもないときの案内に出す） */
    const app_entry_t *apps;
    int app_count;
    const char *apps_dir;
    void (*launch_app)(const app_entry_t *app);
    const char *muse_bridge;        /* Widget strip の Muse：つなぐプログラムのコマンド。NULL なら、つながない */
    bool start_in_apps;             /* Apps タブを開いて始める（アプリから戻ったとき） */
    /* System タブの Wi-Fi ボタンで動かすアプリ（skjar-wifi。登録ファイルはなく、main.c が作る）。
     * 動かすのは launch_app。installed が false ならボタンを薄くする */
    const app_entry_t *wifi_app;
    bool start_in_system;           /* System タブを開いて始める（Wi-Fi から戻ったとき） */
} ui_actions_t;

void ui_create(const ui_actions_t *actions);

/* RP2040 から届いた状態を画面に出す（link の changed から呼ぶ） */
void ui_show_link_state(const link_state_t *state);

/* RP2040 から届いた、タッチキーの割り当て（link の touch_label から呼ぶ） */
void ui_set_touch_label(int layer, int index, const char *code);

/* USER キー（link の user_key から）：U1〜U6 でタブを開く（タブの並び順） */
void ui_user_key(int id, bool pressed);

/* 文字や機能のキーが押された（link の activity から）：設定によって Keys タブに戻る。画面を消していたら点ける */
void ui_activity(void);

/* Enter が押された（link の enter から。ui_activity の後に呼ばれる） */
void ui_enter(void);

/* 文字や機能のキーではないキーが押された（link の other_key から）：画面を消していたら点ける。
 * 修飾キーとレイヤーキー（modifier）は音も鳴らす。Keys タブには戻らず、打鍵数にも数えない */
void ui_other_key(bool modifier);

/* RP2040 から届いた行を読み終えた（link_poll のあとで呼ぶ）：その間に押されたキーの音を鳴らす */
void ui_keys_done(void);

/* UI を終わるとき：キーの音のファイルを消す */
void ui_shutdown(void);

/* いま開いているタブの名前（--tab に渡す形。アプリから戻ったときに、同じタブで始めるため） */
const char *ui_tab(void);

/* 画面を消しているなら、待たずにすぐ戻す（UI を終わるとき） */
void ui_screen_restore(void);

/* 録画（recorder.c）から：台本どおりに見せる操作。ui_demo_start のあとは、指を読まない */
void ui_demo_start(void);
void ui_demo_tab(int tab);                      /* 0 Keys、1 Pad、2 Deck、3 Media、4 Apps、5 System */
void ui_demo_touch_key(int index, bool down);   /* タッチキーを押した・離した（見た目と TK） */
void ui_demo_finger(int x, int y, bool down);   /* 指 1 本を置いた・動かした・離した（画面の px） */
void ui_demo_look(int look);                    /* 0 Plain、1 Glass、2 Steam、3 Sport、4 Cyber、5 Term（保存しない） */
/* Media タブ：source が 0 なら PC、1 なら SKJAR に替える（−1 なら替えない）。button が 0 以上なら、
 * SKJAR のときにそのボタン（0 前、1 再生 / 一時停止、2 停止、3 次、4 消音、5 音量 −、6 音量 ＋）を押す */
void ui_demo_media(int source, int button);
void ui_demo_movie(void);                       /* 隠し機能の動画を始める（時計を 5 回叩いたのと同じ） */

#endif /* SKJAR_UI_H */
