/*
 * Wi-Fi の操作（NetworkManager の nmcli を子プロセスで動かす）。待たない：始めて、wifi_poll で終わりを受け取る。
 * 一度に 1 つ（動いている間の wifi_refresh などは false を返す）。
 *
 * demo（Windows の窓と --demo）：nmcli の代わりに、中のにせものの nmcli が答える（同じ出力の形で、
 *   読む側の nmparse.c も通す）。パスワードは README の「Windows で試す」。
 */
#ifndef SKJAR_WIFI_H
#define SKJAR_WIFI_H

#include <stdbool.h>

#include "nmparse.h"

typedef struct {
    net_t nets[NET_MAX];        /* 見えている Wi-Fi（つながっているもの、電波の強い順） */
    int n;
    bool has_device;            /* Wi-Fi のデバイスがある */
    char dev[32];               /* wlan0 など */
    char connection[NET_NAME_MAX];  /* つながっている接続の名前（なければ空） */
    char ip[64];                /* IPv4 アドレス（なければ空） */
} wifi_state_t;

typedef enum {
    WIFI_EV_NONE,
    WIFI_EV_REFRESHED,          /* 一覧を読み直した */
    WIFI_EV_CONNECTED,          /* つながった（一覧も読み直してある） */
    WIFI_EV_FORGOTTEN,          /* 保存した接続を消した（同上） */
    WIFI_EV_FAILED,             /* 失敗した。wifi_error に理由 */
} wifi_event_t;

void wifi_init(bool demo);
void wifi_demo_instant(void);   /* テスト用：にせものの nmcli を待たせない */
void wifi_shutdown(void);       /* 動いている nmcli を止める */

bool wifi_busy(void);
const char *wifi_busy_what(void);   /* 動いている操作の説明（"Scanning" など）。動いていなければ "" */

/* 一覧を読み直す。rescan なら、電波を探し直してから（数秒かかる） */
bool wifi_refresh(bool rescan);
/* つなぐ。password が NULL なら、保存した接続（あれば）かパスワードなしでつなぐ。
 * 保存した接続にパスワードを渡すと、その接続のパスワードを書き換えてからつなぐ。
 * 新しい Wi-Fi につなげなかったときは、nmcli が作った接続を消す（間違えたパスワードを残さない） */
bool wifi_connect(const net_t *net, const char *password);
/* 保存した接続を消す（つながっていれば切れる） */
bool wifi_forget(const net_t *net);

/* 10 ms ごとに呼ぶ */
wifi_event_t wifi_poll(void);

const wifi_state_t *wifi_state(void);
const char *wifi_error(void);

#endif /* SKJAR_WIFI_H */
