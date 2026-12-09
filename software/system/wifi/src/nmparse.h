/*
 * nmcli（NetworkManager）の出力を読む。プロセスを動かさない部分だけ（テストで確かめる）。
 *
 * nmcli の -t（terse）の出力は、1 行が「:」で区切った欄で、値の中の「:」は「\:」、「\」は「\\」になる。
 */
#ifndef SKJAR_NMPARSE_H
#define SKJAR_NMPARSE_H

#include <stdbool.h>
#include <stddef.h>

#define NET_MAX       64
#define NET_SSID_MAX  130       /* SSID は 32 バイトまで。nmcli が文字をエスケープしても入るように */
#define NET_NAME_MAX  130       /* 接続の名前（NetworkManager のプロファイル） */
#define NET_SEC_MAX   32

typedef struct {
    char ssid[NET_SSID_MAX];
    int signal;                 /* 0〜100 */
    char security[NET_SEC_MAX]; /* "WPA2"、"WPA1 WPA2" など。空ならパスワードなし */
    bool in_use;                /* いまつながっている */
    char profile[NET_NAME_MAX]; /* 保存した接続の名前。空なら保存していない */
} net_t;

/* terse の 1 行を欄に分ける（エスケープを戻す）。buf に書き、out[i] がそれぞれの欄を指す。欄の数を返す */
int nmparse_fields(const char *line, char *buf, size_t size, char **out, int max);

/* 欄が 1 つの出力（-g の値）のエスケープを戻す。行末の改行は落とす */
void nmparse_unescape(const char *in, char *out, size_t size);

/* `nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi list` を読む。名前のない（隠した）ものは入れない。
 * 同じ SSID が何台もあれば 1 つにまとめる（強いほうの電波、どれかにつながっていれば in_use）。
 * つながっているもの、電波の強い順、名前の順に並べる。数を返す */
int nmparse_wifi_list(const char *text, net_t *out, int max);

/* `nmcli -t -f DEVICE,TYPE,STATE,CONNECTION device` から、最初の Wi-Fi のデバイスを探す。
 * connection にはつながっている接続の名前（なければ空）を入れる */
bool nmparse_wifi_device(const char *text, char *dev, size_t dev_size, char *connection, size_t conn_size);

/* `nmcli -t -f NAME,TYPE connection show` から、Wi-Fi の接続の名前を並べる。数を返す */
int nmparse_wifi_profiles(const char *text, char names[][NET_NAME_MAX], int max);

/* `nmcli -t -f IP4.ADDRESS device show <dev>` から、最初の IPv4 アドレス（/24 は落とす） */
bool nmparse_ip4(const char *text, char *ip, size_t size);

/* 保存した接続（名前と SSID）を、一覧の SSID に結びつける。一覧にない SSID は何もしない */
void nmparse_mark_saved(net_t *nets, int n, const char *ssid, const char *profile);

/* 電波の強さを、棒の数（0〜4）にする */
int nmparse_bars(int signal);

/* WPA のパスワードとして使えるか（8〜63 文字の ASCII か、16 進の 64 文字） */
bool nmparse_psk_ok(const char *pw);

/* nmcli のエラーの出力から、画面に出す 1 行を取り出す（最後の空でない行。「Error: 」は落とす） */
void nmparse_error(const char *text, char *out, size_t size);

#endif /* SKJAR_NMPARSE_H */
