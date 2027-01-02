/*
 * Deck の状態：ボタンの見た目、足りない画像の取り寄せ（USB と Wi-Fi）、つながりの様子。
 * 画面（deck_view.c）は、変わったと知らされたボタンだけを描き直す。
 *
 * ボタンの番号は、左上を 0 として右へ、次の段へ。いまは画面のタッチだけが deck_model_press を呼ぶが、
 * 物理キーや、キーの RGB の表示も、この番号と deck_button_t だけで足せる。
 */
#ifndef SKJAR_DECK_MODEL_H
#define SKJAR_DECK_MODEL_H

#include <stdbool.h>
#include <stdint.h>

#include "deck_cache.h"

#define DECK_COLS_MAX    16
#define DECK_ROWS_MAX    4
#define DECK_KEYS_MAX    (DECK_COLS_MAX * DECK_ROWS_MAX)
#define DECK_TEXT_MAX    240                /* 字の長さ（バイト） */
#define DECK_IMAGE_MAX   (256 * 1024)       /* 1 枚の PNG の大きさ（bridge/src/images.js の IMAGE_MAX） */

typedef struct {
    bool pressed;                       /* Companion が押されているとみなしている */
    bool dynamic;                       /* よく変わる画像 */
    uint32_t bg, fg;
    char text[DECK_TEXT_MAX + 1];
    bool has_image;
    uint8_t image[DECK_ID_LEN];
    deck_blob_t *blob;                  /* 画像。まだ届いていなければ NULL */
} deck_button_t;

typedef enum {
    DECK_NO_BRIDGE = 0,                 /* PC のブリッジとつながっていない */
    DECK_NO_COMPANION,                  /* ブリッジはいるが、Companion がいない */
    DECK_PENDING,                       /* Companion の承認待ち */
    DECK_READY,
} deck_link_t;

typedef struct {
    deck_link_t link;
    int page;                           /* わからなければ 0 */
    bool can_change_page;
    bool wifi;                          /* 画像を Wi-Fi で取れる */
    int waiting;                        /* 出ているボタンの、まだ届いていない画像 */
    int sync_done, sync_total;          /* ほかのページの先読み（ページの数）。していなければ 0 */
} deck_status_t;

typedef struct {
    void (*button)(int key);            /* ボタンの見た目が変わる。blob が替わるときは、古い blob がまだあるうちにも呼ぶ */
    void (*status)(void);
} deck_model_callbacks_t;

/* device は 16 進 16 文字。send は、行の中身（"DK," の後ろ）を送る。wifi_address は確認用（NULL なら自分で調べる） */
void deck_model_init(int cols, int rows, int image_px, const char *device, void (*send)(const char *body),
                     const char *wifi_address, const deck_model_callbacks_t *cb);
void deck_model_deinit(void);

void deck_model_receive(const char *body, uint32_t now_ms);
void deck_model_poll(uint32_t now_ms);  /* 10 ms ごとくらい */

const deck_button_t *deck_model_button(int key);
const deck_status_t *deck_model_status(void);

/* 操作。使えない状態のときは送らずに false を返す（あとからも送らない） */
bool deck_model_press(int key, bool down);
bool deck_model_change_page(bool forward);
bool deck_model_sync_all(void);

/* base64url。読めた・書けた長さを返す。読めなければ -1 */
int deck_base64_decode(const char *in, uint8_t *out, int max);
void deck_id_encode(const uint8_t id[DECK_ID_LEN], char out[23]);

#endif
