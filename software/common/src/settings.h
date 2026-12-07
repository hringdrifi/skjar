/*
 * UI の設定。テキストのファイル（1 行に 1 つ、`名前=値`）に保存する。
 *   Linux   ：$XDG_CONFIG_HOME/skjar/ui.conf（なければ ~/.config/skjar/ui.conf）
 *   Windows ：%APPDATA%\skjar\ui.conf
 */
#ifndef SKJAR_SETTINGS_H
#define SKJAR_SETTINGS_H

#include <stdbool.h>

/* キー入力で Keys タブに戻るか */
typedef enum {
    RETURN_NEVER = 0,       /* 戻らない */
    RETURN_KEY_OPENED,      /* キー（USER キー）で開いたときだけ戻る */
    RETURN_ALWAYS,          /* いつでも戻る */
} return_mode_t;

/* タッチキーの上で指を動かすと Pad タブへ移るか（System タブの Swipe to pad。ui の keytap.h） */
typedef enum {
    SWIPE_PAD_OFF = 0,      /* 移らない。タッチキーは触れたときに打つ */
    SWIPE_PAD_STAY,         /* 移る（タッチキーは離したときに打つ）。Pad タブに残る */
    SWIPE_PAD_RETURN,       /* 移る。パッドを触らないまましばらくたつか、文字を打つと、Keys タブに戻る */
} swipe_pad_t;

/* 画面の見た目（System タブの Look） */
typedef enum {
    LOOK_PLAIN = 0,         /* 背景なし、ボタンは不透明 */
    LOOK_GLASS,           /* 背景の画像（background.h）と、半透明のボタン */
    LOOK_STEAM,             /* スチームパンク風：真鍮と銅のボタン、歯車の背景（ui の skin.h） */
    LOOK_SPORT,             /* スポーツカーの内装風：黒地に白と赤、カーボン織りの背景（ui の skin.h） */
    LOOK_COUNT
} look_t;

/* ウィジェット（widgets.h の widget_id_t の順。0 の None はいつも出す） */
#define SETTINGS_WIDGETS 5

typedef struct {
    return_mode_t return_mode;
    look_t look;
    bool widgets[SETTINGS_WIDGETS];     /* System タブで有効にしたウィジェット。初期値はどれも無効 */
    int shown_widget;                   /* Widget strip に出していたもの（次の起動でも同じものから） */
    char news_feeds[160];               /* News のジャンル（fetch_news.py の名前をカンマで。空なら主要ニュース） */
    char weather_city[48];              /* Weather の場所（英語の地名。空なら fetch_weather.py の初期値の東京） */
    swipe_pad_t swipe_pad;              /* タッチキーを離したときに打ち、キーの上で指を動かすと Pad タブへ移る */
    int screen_off_s;                   /* 触らず、打たずにこの秒数がたったら画面を消す。0 なら消さない */
} settings_t;

/* 画面を消すまでの秒数の上限（1 日） */
#define SETTINGS_SCREEN_OFF_MAX_S 86400

/* path が NULL なら上の場所を使う */
void settings_load(const char *path);
void settings_save(void);
/* true なら、settings_save で書かない（録画のとき。台本で変えた設定を残さない） */
void settings_set_readonly(bool readonly);
bool settings_is_readonly(void);
settings_t *settings(void);

/* 設定のファイルを置くフォルダ（settings_load のあと。隠し機能の動画もここに置く） */
const char *settings_dir(void);

#endif /* SKJAR_SETTINGS_H */
