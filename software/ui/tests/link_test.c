/* link.c の行の組み立てと読み取りのテスト（LVGL を使わない） */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "link.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static int changed_count, shutdown_count, activity_count, enter_count, mod_count, aux_count;

static void on_changed(const link_state_t *s, void *u) { (void)s; (void)u; changed_count++; }
static void on_shutdown(void *u) { (void)u; shutdown_count++; }
static void on_activity(void *u) { (void)u; activity_count++; }
static void on_enter(void *u) { (void)u; enter_count++; }
static char deck_body[200];
static void on_deck(const char *body, void *u) { (void)u; snprintf(deck_body, sizeof deck_body, "%s", body); }
static void on_other_key(bool modifier, void *u) { (void)u; if (modifier) mod_count++; else aux_count++; }

int main(void)
{
    /* CRC-8（多項式 0x07、初期値 0）の確認値："123456789" → 0xF4 */
    CHECK(link_crc8("123456789", 9) == 0xF4);

    char line[80];
    size_t n = link_format(line, sizeof line, "ALIVE,0");
    CHECK(n > 0 && line[n - 1] == '\n');
    printf("example: %s", line);

    const link_callbacks_t cb = { .changed = on_changed, .shutdown = on_shutdown,
                                 .activity = on_activity, .enter = on_enter,
                                 .other_key = on_other_key, .deck = on_deck };
    link_open("-", &cb);
    CHECK(!link_state()->connected);

    /* 正しい行 */
    link_format(line, sizeof line, "PWR,B,1.5A");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 100));
    CHECK(link_state()->connected);
    CHECK(link_state()->port == 'B');
    CHECK(link_state()->current == LINK_CURRENT_1A5);

    /* 前にカーネルのログが付いていても読める */
    char mixed[128];
    link_format(line, sizeof line, "OUT,CM0");
    line[strlen(line) - 1] = '\0';
    snprintf(mixed, sizeof mixed, "[   12.345] usb 1-1: new device$SK,garbage%s", line);
    CHECK(link_handle_line(mixed, 200));
    CHECK(link_state()->out == LINK_OUT_CM0);

    /* CRC が合わない行は捨てる */
    link_format(line, sizeof line, "LAYER,2");
    line[strlen(line) - 1] = '\0';
    line[5] = 'X';
    CHECK(!link_handle_line(line, 300));
    CHECK(link_state()->layer == -1);

    /* 範囲外の値は無視する */
    link_format(line, sizeof line, "BLMAX,300");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 400));
    CHECK(link_state()->bl_max == 255);

    /* 知らないコマンドは捨てるが、つながりの印にはなる */
    link_format(line, sizeof line, "FUTURE,1,2");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 500));

    link_format(line, sizeof line, "SHUTDOWN");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 600));
    CHECK(shutdown_count == 1);

    /* ACT は activity だけ、ACT,ENT は activity と enter。ほかの引数は捨てる */
    link_format(line, sizeof line, "ACT");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 610));
    link_format(line, sizeof line, "ACT,ENT");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 620));
    link_format(line, sizeof line, "ACT,X");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 630));
    CHECK(activity_count == 2);
    CHECK(enter_count == 1);
    CHECK(mod_count == 0 && aux_count == 0);

    /* ACT,MOD と ACT,AUX は other_key だけ（activity は呼ばない） */
    link_format(line, sizeof line, "ACT,MOD");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 630));
    CHECK(mod_count == 1 && aux_count == 0);
    link_format(line, sizeof line, "ACT,AUX");
    line[strlen(line) - 1] = '\0';
    CHECK(link_handle_line(line, 630));
    CHECK(mod_count == 1 && aux_count == 1);
    CHECK(activity_count == 2);
    CHECK(enter_count == 1);

    /* 3 秒届かなければ、つながっていないことにして、状態を消す */
    link_poll(630 + 3000);
    CHECK(!link_state()->connected);
    CHECK(link_state()->port == 0);

    /* キーのライトの色（LEDC）：14 キーずつ、1 キーに 16 進 3 文字（R、G、B。0〜255 を 0〜15 に）。
     * いちばん長い行でも 64 バイトに収まる */
    static uint8_t rgb[42][3];
    rgb[0][0] = 255; rgb[0][1] = 128; rgb[0][2] = 8;        /* → F、8、0 */
    rgb[1][0] = 9;   rgb[1][1] = 17;  rgb[1][2] = 247;      /* → 1、1、F */
    rgb[41][1] = 255;
    char body[64];
    n = link_format_ledc(body, sizeof body, 0, rgb, 14);
    CHECK(n == 7 + 42);
    CHECK(strncmp(body, "LEDC,0,F8011F000", 16) == 0);
    n = link_format_ledc(body, sizeof body, 28, rgb, 14);
    CHECK(n == 8 + 42);
    CHECK(strcmp(body + n - 3, "0F0") == 0);
    n = link_format(line, sizeof line, body);
    CHECK(n > 0 && n <= 64);
    CHECK(link_format_ledc(body, sizeof body, 30, rgb, 14) == 0);    /* 42 キーを越える */
    CHECK(link_format_ledc(body, 16, 0, rgb, 14) == 0);              /* 入らない */

    /* DK：長い行も、中身を分けずに deck に渡す。ほかのコマンドの長い行は捨てる */
    char payload[200], big[220];
    int m = snprintf(payload, sizeof payload, "SK,DK,D,1,2,3,C,4,0,%0160d", 7);
    snprintf(big, sizeof big, "$%s*%02X", payload, link_crc8(payload, (size_t)m));
    CHECK(link_handle_line(big, 4000));
    CHECK(strcmp(deck_body, payload + 6) == 0);
    m = snprintf(payload, sizeof payload, "SK,ACT,%0160d", 7);
    snprintf(big, sizeof big, "$%s*%02X", payload, link_crc8(payload, (size_t)m));
    CHECK(!link_handle_line(big, 4000));

    link_close();
    if (failures == 0)
        printf("link_test: ok\n");
    return failures ? 1 : 0;
}
