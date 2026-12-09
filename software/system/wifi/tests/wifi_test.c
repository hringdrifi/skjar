/* nmparse.c（nmcli の出力を読む）と、にせものの nmcli を通した wifi.c の手順のテスト */
#include <stdio.h>
#include <string.h>

#include "../src/nmparse.h"
#include "../src/wifi.h"

static int failures;

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

static void test_fields(void)
{
    char buf[256], *f[4];
    CHECK(nmparse_fields("*:Office\\:5G:41:WPA2 WPA3", buf, sizeof buf, f, 4) == 4);
    CHECK(strcmp(f[0], "*") == 0);
    CHECK(strcmp(f[1], "Office:5G") == 0);
    CHECK(strcmp(f[2], "41") == 0);
    CHECK(strcmp(f[3], "WPA2 WPA3") == 0);
    CHECK(nmparse_fields("a\\\\b::c\r\n", buf, sizeof buf, f, 4) == 3);
    CHECK(strcmp(f[0], "a\\b") == 0 && f[1][0] == '\0' && strcmp(f[2], "c") == 0);
    char out[64];
    nmparse_unescape("Office\\:5G\n", out, sizeof out);
    CHECK(strcmp(out, "Office:5G") == 0);
}

static void test_list(void)
{
    net_t n[NET_MAX];
    const char *text =
        " :Cafe:58:--\n"
        " ::70:WPA2\n"                  /* 隠した SSID は入れない */
        " :Home:60:WPA2\n"
        "*:Home:82:WPA2\n"              /* 同じ SSID の 2 台目：強いほうと、つながっている印を取る */
        " :Weak:3:WPA1 WPA2\n"
        "broken line\n";
    int count = nmparse_wifi_list(text, n, NET_MAX);
    CHECK(count == 3);
    CHECK(strcmp(n[0].ssid, "Home") == 0 && n[0].in_use && n[0].signal == 82);
    CHECK(strcmp(n[1].ssid, "Cafe") == 0 && n[1].security[0] == '\0');
    CHECK(strcmp(n[2].ssid, "Weak") == 0 && strcmp(n[2].security, "WPA1 WPA2") == 0);
    nmparse_mark_saved(n, count, "Home", "netplan-wlan0-Home");
    CHECK(strcmp(n[0].profile, "netplan-wlan0-Home") == 0);
    CHECK(n[1].profile[0] == '\0');
    CHECK(nmparse_wifi_list("", n, NET_MAX) == 0);
}

static void test_device_profiles_ip(void)
{
    char dev[32], conn[NET_NAME_MAX];
    CHECK(nmparse_wifi_device("eth0:ethernet:unavailable:\nwlan0:wifi:connected:My Home\nlo:loopback:connected:lo\n",
                              dev, sizeof dev, conn, sizeof conn));
    CHECK(strcmp(dev, "wlan0") == 0 && strcmp(conn, "My Home") == 0);
    CHECK(nmparse_wifi_device("wlan0:wifi:disconnected:--\n", dev, sizeof dev, conn, sizeof conn));
    CHECK(conn[0] == '\0');
    CHECK(!nmparse_wifi_device("lo:loopback:connected:lo\n", dev, sizeof dev, conn, sizeof conn));

    char names[4][NET_NAME_MAX];
    CHECK(nmparse_wifi_profiles("Wired connection 1:802-3-ethernet\nHome:802-11-wireless\nA\\:B:802-11-wireless\n",
                                names, 4) == 2);
    CHECK(strcmp(names[0], "Home") == 0 && strcmp(names[1], "A:B") == 0);

    char ip[64];
    CHECK(nmparse_ip4("IP4.ADDRESS[1]:192.168.1.23/24\nIP4.ADDRESS[2]:10.0.0.2/8\n", ip, sizeof ip));
    CHECK(strcmp(ip, "192.168.1.23") == 0);
    CHECK(!nmparse_ip4("IP4.GATEWAY:192.168.1.1\n", ip, sizeof ip));
}

static void test_misc(void)
{
    CHECK(nmparse_bars(90) == 4 && nmparse_bars(55) == 3 && nmparse_bars(30) == 2 && nmparse_bars(10) == 1);
    CHECK(nmparse_bars(0) == 0);
    CHECK(!nmparse_psk_ok("short"));
    CHECK(nmparse_psk_ok("12345678"));
    CHECK(!nmparse_psk_ok("1234567890123456789012345678901234567890123456789012345678901234x"));
    CHECK(nmparse_psk_ok("0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF"));
    CHECK(!nmparse_psk_ok("0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEG"));
    char e[128];
    nmparse_error("Warning: something\nError: Connection activation failed: Secrets were required.\n\n", e, sizeof e);
    CHECK(strcmp(e, "Connection activation failed: Secrets were required") == 0);
    nmparse_error("", e, sizeof e);
    CHECK(strcmp(e, "nmcli failed") == 0);
}

/* にせものの nmcli で、一連の操作を通す */
static wifi_event_t wait_event(void)
{
    for (int i = 0; i < 1000; i++) {
        wifi_event_t ev = wifi_poll();
        if (ev != WIFI_EV_NONE)
            return ev;
    }
    return WIFI_EV_NONE;
}

static const net_t *find(const char *ssid)
{
    static const net_t none;
    const wifi_state_t *s = wifi_state();
    for (int i = 0; i < s->n; i++)
        if (strcmp(s->nets[i].ssid, ssid) == 0)
            return &s->nets[i];
    fprintf(stderr, "no network %s\n", ssid);
    failures++;
    return &none;
}

static void test_flow(void)
{
    wifi_init(true);
    wifi_demo_instant();
    CHECK(wifi_refresh(true));
    CHECK(!wifi_refresh(false));                /* 一度に 1 つ */
    CHECK(wait_event() == WIFI_EV_REFRESHED);
    const wifi_state_t *s = wifi_state();
    CHECK(s->has_device && strcmp(s->dev, "wlan0") == 0);
    CHECK(s->n == 5);
    CHECK(strcmp(s->nets[0].ssid, "SKJAR-Home") == 0 && s->nets[0].in_use);
    CHECK(strcmp(s->ip, "192.168.10.20") == 0);
    CHECK(strcmp(find("Office:5G")->profile, "netplan-wlan0-Office") == 0);   /* 名前の違う保存した接続 */

    /* 保存した接続につなぐ */
    net_t t = *find("Office:5G");
    CHECK(wifi_connect(&t, NULL));
    CHECK(wait_event() == WIFI_EV_CONNECTED);
    CHECK(find("Office:5G")->in_use && !find("SKJAR-Home")->in_use);

    /* 新しい Wi-Fi に、間違えたパスワード：つながらず、nmcli が作った接続は消える */
    t = *find("aterm-1a2b3c-g");
    CHECK(wifi_connect(&t, "wrong-password"));
    CHECK(wait_event() == WIFI_EV_FAILED);
    CHECK(strstr(wifi_error(), "Secrets were required") != NULL);
    CHECK(find("aterm-1a2b3c-g")->profile[0] == '\0');

    /* 正しいパスワード：つながって、保存される */
    t = *find("aterm-1a2b3c-g");
    CHECK(wifi_connect(&t, "password"));
    CHECK(wait_event() == WIFI_EV_CONNECTED);
    CHECK(find("aterm-1a2b3c-g")->in_use && strcmp(find("aterm-1a2b3c-g")->profile, "aterm-1a2b3c-g") == 0);

    /* パスワードのない Wi-Fi */
    t = *find("Cafe Free Wi-Fi");
    CHECK(wifi_connect(&t, NULL));
    CHECK(wait_event() == WIFI_EV_CONNECTED);
    CHECK(find("Cafe Free Wi-Fi")->in_use);

    /* 保存した接続のパスワードを替える（間違い → つながらないが、接続は残る） */
    t = *find("SKJAR-Home");
    CHECK(wifi_connect(&t, "not-the-one"));
    CHECK(wait_event() == WIFI_EV_FAILED);
    CHECK(find("SKJAR-Home")->profile[0] != '\0');
    t = *find("SKJAR-Home");
    CHECK(wifi_connect(&t, "skjar1234"));
    CHECK(wait_event() == WIFI_EV_CONNECTED);

    /* 消す（つながっているものを消すと、切れる） */
    t = *find("SKJAR-Home");
    CHECK(wifi_forget(&t));
    CHECK(wait_event() == WIFI_EV_FORGOTTEN);
    CHECK(find("SKJAR-Home")->profile[0] == '\0' && !find("SKJAR-Home")->in_use);
    CHECK(wifi_state()->connection[0] == '\0' && wifi_state()->ip[0] == '\0');
    t = *find("Neighbor");
    CHECK(!wifi_forget(&t));                    /* 保存していないものは消せない */
    wifi_shutdown();
}

int main(void)
{
    test_fields();
    test_list();
    test_device_profiles_ip();
    test_misc();
    test_flow();
    if (failures) {
        fprintf(stderr, "wifi: %d failure(s)\n", failures);
        return 1;
    }
    printf("wifi: ok\n");
    return 0;
}
