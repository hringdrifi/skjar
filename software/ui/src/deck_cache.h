/*
 * 画像の置き場：メモリと、SD カード（<フォルダ>/<id の 16 進 32 文字>.png）。
 *
 * - id は PNG の SHA-256 の先頭 16 バイト。入れるときと、SD カードから読むときの両方で計算して確かめる。
 *   電源が切れて壊れたファイルは、ここで見つかって消え、取り直しになる（だから fsync はしない。待たされない）
 * - 書くときは .tmp に書いてから名前を変える。残った .tmp は、次の起動で消す
 * - 容量を超えたら、長く使っていないものから消す。使った時刻はファイルの更新時刻に残す（書き込みを減らすため
 *   1 日 1 回まで）
 */
#ifndef SKJAR_DECK_CACHE_H
#define SKJAR_DECK_CACHE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DECK_ID_LEN 16

typedef struct deck_blob {
    uint8_t id[DECK_ID_LEN];
    uint8_t *data;
    size_t len;
    int refs;                   /* 使っている数。0 でも、メモリに余裕がある間は残す */
    uint32_t used;
    struct deck_blob *next;
} deck_blob_t;

/* dir が NULL なら、SD カードには置かない */
void deck_cache_init(const char *dir, size_t disk_limit, size_t ram_limit);
void deck_cache_deinit(void);

/* 画像を借りる。なければ（壊れていても）NULL。使い終わったら deck_cache_release */
deck_blob_t *deck_cache_get(const uint8_t id[DECK_ID_LEN]);
void deck_cache_release(deck_blob_t *blob);
bool deck_cache_has(const uint8_t id[DECK_ID_LEN]);

/* 画像を入れる。data は malloc したもので、成功しても失敗しても、もらい受ける。id と合わなければ false。
 * persist が false なら、SD カードには書かない（よく変わる画像） */
bool deck_cache_put(const uint8_t id[DECK_ID_LEN], uint8_t *data, size_t len, bool persist);

size_t deck_cache_disk_bytes(void);

#endif
