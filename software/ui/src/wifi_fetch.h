/*
 * Wi-Fi で画像を取る（../protocol.md の 5 章）。待たずに少しずつ進める HTTP のクライアントで、一度に 1 枚。
 */
#ifndef SKJAR_DECK_WIFI_FETCH_H
#define SKJAR_DECK_WIFI_FETCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    WIFI_FETCH_OK,              /* data は malloc したもので、受け取った側のもの */
    WIFI_FETCH_MISSING,         /* ブリッジが持っていない（404） */
    WIFI_FETCH_FAILED,          /* つながらない、答えがない、断られた */
} wifi_fetch_result_t;

typedef void (*wifi_fetch_cb_t)(wifi_fetch_result_t result, uint8_t *data, size_t len);

/* 接続先（USB で届いたもの）。ip は "192.168.1.5"。読めなければ false */
bool wifi_fetch_set(const char *ip, int port, const uint8_t *key, size_t key_len);
void wifi_fetch_clear(void);

/* 取り始める。id は base64url の 22 文字。前のものが終わっていなければ false */
bool wifi_fetch_start(const char *id, size_t max_len, wifi_fetch_cb_t cb, uint32_t now_ms);
bool wifi_fetch_busy(void);
void wifi_fetch_poll(uint32_t now_ms);

/* この機器の Wi-Fi のアドレスを "192.168.1.5/24" の形で書く。つながっていなければ空にして false */
bool wifi_fetch_address(char *out, size_t size);

#endif
