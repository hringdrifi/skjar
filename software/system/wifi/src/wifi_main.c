/*
 * skjar-wifi：Wi-Fi の接続先を変える（見えている Wi-Fi の一覧から選んでつなぐ、パスワードを打つ、保存した接続を消す）。
 * タッチ UI（skjar-ui）とは別の実行ファイルで、タッチ UI の System タブの「Wi-Fi」から起動する（コンソールからも動く）。
 * 動いている間は物理キーを CM0 が受け取る（サイバーデッキモード）ので、パスワードは物理キーで打てる。
 * Esc か、左上の × のボタン（タッチ）で終わり、UI（コンソールから起動したときはコンソール）に戻る。
 *
 * 画面と操作は wifi_view.c、nmcli を動かすのは wifi.c、nmcli の出力を読むのは nmparse.c。
 * NetworkManager の設定を変えるので、root で動かす（UI は root のまま起動する。コンソールからは sudo）。
 *
 * 実機（fbdev）：skjar-recorder と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで動かす。Windows には nmcli がないので、いつも --demo。
 *
 * 見た目：タッチ UI の設定（ui.conf の look。System タブの Look）を読んで合わせる（wifi_view.c）。
 *
 * 使い方：skjar-wifi [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                    [--demo] [--look <name>] [--press <keys>] [--snapshot <bmp>]
 *
 * --demo：nmcli の代わりに、中のにせものの nmcli を使う（Wi-Fi のない PC で試す）。
 * --look：確認用。ui.conf の代わりに、この見た目にする（plain glass steam sport cyber term）。
 * --press：確認用。一覧を読んだあと、そのキーを順に押す（> は ↓、< は ↑、| は Enter、~ は Tab、^ は Esc、ほかは文字）。
 * --snapshot：確認用。一覧を読み、--press のキーを押して、nmcli が終わるのを待ってから、画面を BMP に書いて終わる。
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(SKJAR_UI_FBDEV)
#include <errno.h>
#include <fcntl.h>
#include <linux/kd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#include "lvgl.h"

#include "background.h"
#include "keys_source.h"
#include "platform.h"
#include "settings.h"
#include "skin.h"
#include "wifi.h"
#include "wifi_view.h"

#define SCREEN_W 1920
#define SCREEN_H 480

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* タッチ。NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    int demo;                   /* にせものの nmcli */
    const char *press;          /* 確認用：一覧を読んだあとに押すキー */
    const char *snapshot;       /* 画面を BMP に書いて終わる */
    int look;                   /* 確認用：見た目（look_t）。-1 なら ui.conf の look */
} options_t;

static volatile sig_atomic_t quit;
static options_t opt;

static void on_signal(int sig)
{
    (void)sig;
    quit = 1;
}

static void request_quit(void)
{
    quit = 1;
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage: %s [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]\n"
            "          [--demo] [--look <name>] [--press <keys>] [--snapshot <bmp>]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#endif
#if defined(_WIN32)
    opt.demo = 1;
#endif
    opt.zoom = 100;
    opt.look = -1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--demo") == 0) { opt.demo = 1; }
        else if (strcmp(a, "--look") == 0 && v) {
            static const char *const names[] = { "plain", "glass", "steam", "sport", "cyber", "term" };
            for (int k = 0; k < LOOK_COUNT; k++)
                if (strcmp(v, names[k]) == 0)
                    opt.look = k;
            if (opt.look < 0) {
                fprintf(stderr, "--look must be plain, glass, steam, sport, cyber or term\n");
                return -1;
            }
            i++;
        }
        else if (strcmp(a, "--press") == 0 && v) { opt.press = v; i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else { usage(argv[0]); return -1; }
    }
    if (opt.rotate != 0 && opt.rotate != 90 && opt.rotate != 180 && opt.rotate != 270) {
        fprintf(stderr, "--rotate must be 0, 90, 180 or 270\n");
        return -1;
    }
    if (opt.zoom < 25 || opt.zoom > 400) {
        fprintf(stderr, "--zoom must be between 25 and 400\n");
        return -1;
    }
    return 0;
}

/* ---- 描画先（skjar-type と同じやり方） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Wi-Fi");
    if (opt.zoom != 100)
        lv_sdl_window_set_zoom(disp, opt.zoom / 100.0f);
    lv_sdl_mouse_create();
    return 0;
}

static void restore_console(void) {}

#elif defined(SKJAR_UI_WINDOWS)

static int create_display(void)
{
    /* 時刻の関数は、LVGL の Windows のドライバが登録する */
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Wi-Fi", SCREEN_W, SCREEN_H, opt.zoom, true, true);
    if (!disp)
        return -1;
    lv_windows_acquire_pointer_indev(disp);
    return 0;
}

static void restore_console(void) {}

#else /* fbdev */

static int vt_fd = -1;

/* 仮想端末をグラフィックモードにして、コンソールの文字やカーソルがアプリの上に描かれないようにする */
static void take_console(void)
{
    if (!opt.vt_path)
        return;
    vt_fd = open(opt.vt_path, O_RDWR | O_NOCTTY);
    if (vt_fd < 0 || ioctl(vt_fd, KDSETMODE, KD_GRAPHICS) != 0) {
        fprintf(stderr, "cannot switch %s to graphics mode: %s\n", opt.vt_path, strerror(errno));
        if (vt_fd >= 0)
            close(vt_fd);
        vt_fd = -1;
    }
}

static void restore_console(void)
{
    if (vt_fd >= 0) {
        ioctl(vt_fd, KDSETMODE, KD_TEXT);
        close(vt_fd);
        vt_fd = -1;
    }
}

static void touch_found(lv_indev_t *indev, lv_evdev_type_t type, void *user)
{
    (void)user;
    if (type == LV_EVDEV_TYPE_ABS)
        return;
    /* キーボードは keys_source.c が自分で読む。マウスは使わない */
    lv_indev_delete(indev);
}

/* skjar-ui が出ている間は起動しない（skjar-type と同じ flock） */
static bool lock_framebuffer(void)
{
    int fd = open(opt.fb_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return true;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK) {
            fprintf(stderr, "the screen is in use (skjar-ui?). Open the console first: System > Open console\n");
            close(fd);
            return false;
        }
        fprintf(stderr, "cannot lock %s (%s), starting anyway\n", opt.fb_path, strerror(errno));
        close(fd);
    }
    return true;
}

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    if (!lock_framebuffer())
        return -1;
    lv_display_t *disp = lv_linux_fbdev_create();
    if (!disp)
        return -1;
    if (lv_linux_fbdev_set_file(disp, opt.fb_path) != LV_RESULT_OK) {
        fprintf(stderr, "cannot open %s\n", opt.fb_path);
        return -1;
    }
    lv_display_set_dpi(disp, LV_DPI_DEF);
    static const lv_display_rotation_t rot[] = {
        LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90, LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_270,
    };
    lv_display_set_rotation(disp, rot[opt.rotate / 90]);

    /* タッチの座標は、パネルの向きのまま読む。LVGL が画面の回転に合わせて回す */
    if (opt.touch_path) {
        if (!lv_evdev_create(LV_INDEV_TYPE_POINTER, opt.touch_path))
            fprintf(stderr, "cannot open touch device %s\n", opt.touch_path);
    } else if (lv_evdev_discovery_start(touch_found, NULL) != LV_RESULT_OK) {
        fprintf(stderr, "touch device discovery failed\n");
    }
    take_console();
    return 0;
}

#endif

/* ---- 確認用：画面を BMP に書く ---- */

static void put_le(unsigned char *p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

static int write_snapshot(const char *path)
{
    lv_draw_buf_t *shot = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_XRGB8888);
    if (!shot) {
        fprintf(stderr, "snapshot failed\n");
        return 1;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        lv_draw_buf_destroy(shot);
        return 1;
    }
    unsigned char head[54] = { 'B', 'M' };
    put_le(head + 2, 54 + SCREEN_W * SCREEN_H * 4, 4);
    put_le(head + 10, 54, 4);
    put_le(head + 14, 40, 4);
    put_le(head + 18, SCREEN_W, 4);
    put_le(head + 22, (uint32_t)-SCREEN_H, 4);
    put_le(head + 26, 1, 2);
    put_le(head + 28, 32, 2);
    fwrite(head, 1, sizeof head, f);
    for (int y = 0; y < SCREEN_H; y++)
        fwrite(shot->data + (size_t)y * shot->header.stride, 1, SCREEN_W * 4, f);
    fclose(f);
    lv_draw_buf_destroy(shot);
    fprintf(stderr, "wrote %s\n", path);
    return 0;
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    wifi_view_poll();
}

static void press_keys(const char *keys)
{
    for (const char *p = keys; *p; p++) {
        uint32_t k = (unsigned char)*p;
        switch (*p) {
        case '>': k = KEYS_DOWN; break;
        case '<': k = KEYS_UP; break;
        case '|': k = KEYS_ENTER; break;
        case '~': k = KEYS_TAB; break;
        case '^': k = KEYS_ESC; break;
        default: break;
        }
        wifi_view_key(k);
    }
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);
#endif

    wifi_init(opt.demo != 0);
    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }
    /* 見た目：UI と同じスキンと背景を、部品を作る前に出す（skin.h）。設定は読むだけで、書かない */
    settings_load(NULL);
    look_t look = opt.look >= 0 ? (look_t)opt.look : settings()->look;
    lv_obj_t *screen = lv_screen_active();
    skin_init(lv_display_get_default());
    skin_set(look);
    background_create(screen, NULL);    /* Glass はオーロラ（UI の --background の PNG は使わない） */
    background_show(look == LOOK_GLASS ? BACKGROUND_PICTURE : look == LOOK_STEAM ? BACKGROUND_STEAM
                    : look == LOOK_SPORT ? BACKGROUND_SPORT : look == LOOK_CYBER ? BACKGROUND_CYBER
                    : look == LOOK_TERM ? BACKGROUND_TERM : BACKGROUND_NONE);
    wifi_view_create(screen, look, request_quit);
    lv_timer_create(poll_cb, 10, NULL);

    int result = 0;
    bool pressed = opt.press == NULL;
    uint32_t settled = 0;
    while (!quit && lv_display_get_default() != NULL) {
        uint32_t idle = lv_timer_handler();
        if ((opt.press || opt.snapshot) && wifi_view_idle()) {
            if (!pressed) {
                press_keys(opt.press);
                pressed = true;
                settled = 0;
            } else if (opt.snapshot) {
                /* 終わった結果が画面に描かれるまで、少し回す */
                if (!settled)
                    settled = platform_now_ms();
                else if (platform_now_ms() - settled > 200) {
                    result = write_snapshot(opt.snapshot);
                    break;
                }
            }
        } else {
            settled = 0;
        }
        if (idle > 5)
            idle = 5;
        platform_sleep_ms(idle);
    }

    wifi_shutdown();
    restore_console();
    return result;
}
