/*
 * RP2040 との UART のやり取り（docs/protocol.md の 1 章）。
 *
 * 1 行 1 メッセージ：$SK,<コマンド>[,<引数>...]*<CRC-8 の 16 進 2 桁>\n
 * カーネルのログが混ざるので、この形でない行は捨てる。
 */
#ifndef SKJAR_LINK_H
#define SKJAR_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 物理キーの出力先（RP2040 が OUT で知らせる） */
typedef enum {
    LINK_OUT_UNKNOWN = 0,
    LINK_OUT_PC,
    LINK_OUT_CM0,
    LINK_OUT_NONE,
} link_out_t;

/* 使用中のポートの電流宣言（RP2040 が PWR で知らせる） */
typedef enum {
    LINK_CURRENT_UNKNOWN = 0,
    LINK_CURRENT_DEFAULT,
    LINK_CURRENT_1A5,
    LINK_CURRENT_3A,
} link_current_t;

typedef struct {
    bool connected;         /* RP2040 から 3 秒以内に正しい行が届いている */
    char port;              /* 'A' か 'B'。わからないときは 0 */
    link_current_t current;
    int bl_max;             /* バックライトの上限（0〜255）。初期値は 255（上限なし） */
    link_out_t out;         /* キーの送り先（RP2040 が決める。PC：キーボードモード、CM0：サイバーデッキモード） */
    int layer;              /* わからないときは -1 */
    int pc_connected;       /* PC の USB につながっているか（1 / 0）。わからないときは -1 */
} link_state_t;

typedef struct {
    void (*changed)(const link_state_t *state, void *user);  /* 状態が変わった */
    void (*shutdown)(void *user);                            /* SHUTDOWN を受けた */
    /* TKL：タッチキー index（0〜23）の、レイヤー layer での割り当て（keylabel.h の符号） */
    void (*touch_label)(int layer, int index, const char *code, void *user);
    void (*user_key)(int id, bool pressed, void *user);     /* USER：Vial の USER キー */
    void (*activity)(void *user);                            /* ACT：文字や機能のキーが押された（Enter も） */
    void (*enter)(void *user);                               /* ACT,ENT：Enter が押された（activity の後に呼ぶ） */
    /* ACT,MOD / ACT,AUX：文字や機能のキーではないキーが押された（activity は呼ばない）。
     * modifier：修飾キーかレイヤーキー（MOD）。false はメディアキー、マウスキー、電源キーなど（AUX） */
    void (*other_key)(bool modifier, void *user);
    /* DK：Deck の行（RP2040 が PC から中継したもの）。body は "DK," の後ろ（software/deck/protocol.md） */
    void (*deck)(const char *body, void *user);
    void *user;
} link_callbacks_t;

/* 画面にタッチキーを出しているか（初期値 true）。false なら HELLO / ALIVE に `0` を付け、RP2040 は
 * キーボードモードでも物理キーだけで打てるレイヤー（3）にする。コンソールから起動するキーボードモードの
 * アプリは、link_open の前に false にする。タッチ UI は、画面を消している間だけ false にする
 * （docs/protocol.md の 2.6） */
void link_set_touch_keys(bool shown);

/* path を開く。NULL か "-" なら線を開かず、送る行を標準エラーに出すだけにする（PC で試すとき） */
bool link_open(const char *path, const link_callbacks_t *cb);
void link_close(void);

/* 定期的に呼ぶ（10 ms ごとくらい）。受信の処理と、ALIVE の送信、つながりの判定をする */
void link_poll(uint32_t now_ms);

const link_state_t *link_state(void);

/* 画面のタッチキー（0〜23。RP2040 がキーマップの 7〜10 行目として RMK に渡す） */
void link_send_touch_key(int index, bool down);
/* 固定のキー（Media タブなど）。page は 0x07（キーボード）か 0x0C（Consumer） */
void link_send_key(uint8_t page, uint16_t usage, bool down);
/* トラックパッド：dx / dy / v / h は −127〜127。buttons はビット 0 左、1 右、2 中 */
void link_send_pointer(int dx, int dy, uint8_t buttons);
void link_send_wheel(int v, int h);
/* UI を閉じる（コンソールへ）。RP2040 は ALIVE の途切れを待たずに、キーを CM0（I²C）に送り始める。
 * 届かなくても、ALIVE が途切れれば同じことになる（速くするためだけ） */
void link_send_bye(void);
/* キーのライトの 1 コマ（隠し機能の動画）。levels は 42 キー × 明るさ 0〜15、RMK のマトリクスの順 */
void link_send_leds(const uint8_t levels[42]);
/* キーのライトの 1 コマを色で（隠し機能のカラーの動画）。rgb は 42 キー × R、G、B（各 0〜255）、RMK の
 * マトリクスの順。14 キーずつ 3 行の LEDC にして送る。前に送ったのと同じ行は、0.1 秒たつまで送らない
 * （RP2040 は 0.3 秒届かなければライトを消すので、変わらなくても送り続ける） */
void link_send_leds_rgb(const uint8_t rgb[42][3], uint32_t now_ms);
/* LEDC の 1 行の中身（"LEDC,<最初のキー>,<1 キーに 16 進 3 文字>"）を作る（テスト用にも公開）。
 * first から count キー分（count は 14 まで）。入らなければ 0、入れば長さを返す */
size_t link_format_ledc(char *body, size_t size, int first, const uint8_t rgb[][3], int count);
void link_send_uf2(void);
/* Deck の行（"DK," の後ろ）を PC に送る。RP2040 はそのまま中継する。改行まで 64 バイトに収まらなければ送らない */
void link_send_deck(const char *body);

/* CRC-8（多項式 0x07、初期値 0x00、反転なし） */
uint8_t link_crc8(const char *data, size_t len);

/* 送る行を組み立てる（テストとツール用）。body は "SK," の後ろ。行の長さを返す。入らなければ 0 */
size_t link_format(char *out, size_t out_size, const char *body);

/* 受けた 1 行（改行を除く）を処理する。正しい行なら true（テスト用にも公開） */
bool link_handle_line(const char *line, uint32_t now_ms);

/* RP2040 から届いたことにする（PC で試すときの標準入力と、録画の台本）。`LAYER,1` のように中身だけ
 * なら CRC を付け足す。`$SK,...*CC` の形もそのまま受ける */
bool link_inject(const char *body, uint32_t now_ms);
/* 線を開いていないか（link_open に NULL か "-" を渡した。PC で試すとき） */
bool link_is_dry_run(void);

#endif /* SKJAR_LINK_H */
