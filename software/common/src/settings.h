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
    RETURN_PEEK,            /* 一時的に開いたタブ（USER キーか、Swipe to pad で開いた）だけ戻る。画面では Peek */
    RETURN_ALWAYS,          /* いつでも戻る */
} return_mode_t;

/* タッチキーの上で指を動かすと Pad タブへ移るか（System タブの Swipe to pad。ui の keytap.h） */
typedef enum {
    SWIPE_PAD_OFF = 0,      /* 移らない。タッチキーは触れたときに打つ */
    SWIPE_PAD_STAY,         /* 移る（タッチキーは離したときに打つ）。Pad タブに残る */
    SWIPE_PAD_RETURN,       /* 移る。パッドを触らないまましばらくたつと、Keys タブに戻る（打ったときは return_mode） */
} swipe_pad_t;

/* 画面の見た目（System タブの Look） */
typedef enum {
    LOOK_PLAIN = 0,         /* 背景なし、ボタンは不透明 */
    LOOK_GLASS,           /* 背景の画像（background.h）と、半透明のボタン */
    LOOK_STEAM,             /* スチームパンク風：真鍮と銅のボタン、歯車の背景（skin.h） */
    LOOK_SPORT,             /* スポーツカーの内装風：黒地に白と赤、カーボン織りの背景（skin.h） */
    LOOK_CYBER,             /* サイバーパンクのコンソール風：黒地にネオンの水色と桃色、格子と走査線の背景（skin.h） */
    LOOK_TERM,              /* 古い CRT 端末の画面風：ミント色の蛍光体とアンバー、走査線の背景（skin.h） */
    LOOK_COUNT
} look_t;

/* Media タブのボタンが操作する相手 */
typedef enum {
    MEDIA_PC = 0,           /* つないだ PC（HID のメディアキーを送る） */
    MEDIA_LOCAL,            /* CM0 で鳴らす音楽（SD カードのフォルダの曲。ui の music.h） */
} media_source_t;

/* ウィジェット（widgets.h の widget_id_t の順。0 の None はいつも出す） */
#define SETTINGS_WIDGETS 6

typedef struct {
    return_mode_t return_mode;
    look_t look;
    bool widgets[SETTINGS_WIDGETS];     /* System タブで有効にしたウィジェット。初期値はどれも無効 */
    int shown_widget;                   /* Widget strip に出していたもの（次の起動でも同じものから） */
    char news_feeds[160];               /* News のジャンル（fetch_news.py の名前をカンマで。空なら主要ニュース） */
    char weather_city[48];              /* Weather の場所（英語の地名。空なら fetch_weather.py の初期値の東京） */
    swipe_pad_t swipe_pad;              /* タッチキーを離したときに打ち、キーの上で指を動かすと Pad タブへ移る */
    int screen_off_s;                   /* 触らず、打たずにこの秒数がたったら画面を消す。0 なら消さない */
    media_source_t media_source;        /* Media タブのボタンの相手（PC / SKJAR） */
    char music_dir[256];                /* CM0 で鳴らす曲のフォルダ。空なら settings_music_dir の初期値 */
    char music_mixer[48];               /* 音量を変える ALSA のコントロール（amixer sset の名前）。空なら変えない */
    int music_volume;                   /* CM0 で鳴らす音量（0〜100。100 が 0 dB） */
    int key_sound;                      /* キーを打つと、CM0 がタイプライターのような音を鳴らす（ui の keysound.h）。
                                         * 0 切、1 Clack、2 Thock、3 Snap */
    bool enter_bell;                    /* キーの音で、Enter のときにベルを鳴らす（初期値）。false なら、ほかのキーと同じ音 */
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

/* 消えても困らないもの（Deck タブの画像）を置くフォルダ。Linux：$XDG_CACHE_HOME/skjar（なければ ~/.cache/skjar）、
 * Windows：%LOCALAPPDATA%\skjar。作るのは使う側 */
const char *settings_cache_dir(void);

/* CM0 で鳴らす曲のフォルダ（settings_load のあと）：設定の music_dir。空なら、ホームの Music
 * （Linux：~/Music、Windows：%USERPROFILE%\Music） */
const char *settings_music_dir(void);

#endif /* SKJAR_SETTINGS_H */
