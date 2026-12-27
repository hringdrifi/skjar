/*
 * skjar-rogue：氷河の下の溶岩洞を降りていく、ドット絵のローグライク。部屋と通路はそのつど作られ、
 * 1 歩ごとにターンが進む。10 階の「残り火の石」を持って地上へ戻れば勝ち、倒れたら最初から。
 * タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール（サイバーデッキモード）から起動し、画面いっぱいに出す。
 * Esc（確かめてから）か、左上の × のボタン（タッチ）で終わり、コンソール（タッチ UI の Apps タブから起動したときは UI）に戻る。
 *
 * コンソールでは物理キーが CM0 に届いている（HID over I²C）ので、RP2040 とのやり取り（UART）は使わない。
 * 画面は rogue_view.c、中身（地図、魔物、品物、戦い）は game.c、ドット絵は sprites.c、音は sound.c、
 * キーは software/common/src/keys_source.c。
 *
 * 実機（fbdev）：skjar-run と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで遊ぶ。
 *
 * 使い方：skjar-rogue [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                     [--config <path>] [--out <alsa>] [--seed <n>] [--snapshot <bmp> [--depth <n>] [--steps <n>] [--keys <keys>]]
 *
 * --out：音を出すデバイス（aplay の -D）。Windows では使わない。
 * --seed：階の作り方を決める数（同じ数なら同じ地図）。決めなければ起動した時刻から。
 * --snapshot：確認用。--depth 階まで降り、--steps 手でたらめに歩いた画面を BMP に書いて終わる。
 *   --keys を付けると、そのあと書いた順にキーを押したことにする（~ は Esc、! は Enter）。
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#define SEP "\\"
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir((p), 0755)
#define SEP "/"
#endif

#if defined(SKJAR_UI_FBDEV)
#include <errno.h>
#include <fcntl.h>
#include <linux/kd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#include "lvgl.h"

#include "keys_source.h"
#include "platform.h"
#include "rogue_view.h"
#include "settings.h"
#include "sound.h"

#define SCREEN_W 1920
#define SCREEN_H 480

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* タッチ（× のボタン用）。NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *config_path;    /* 最高点のファイル。NULL なら skjar-ui の設定と同じフォルダの rogue.conf */
    const char *out_device;     /* 音を出すデバイス（aplay の -D）。NULL なら既定 */
    unsigned long seed;         /* 0 なら起動した時刻から */
    const char *snapshot;       /* 確認用：画面を BMP に書いて終わる */
    int depth, steps;           /* --snapshot で降りる階と、歩く数 */
    const char *keys;           /* --snapshot で、そのあと押したことにするキー */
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
            "          [--config <path>] [--out <alsa>] [--seed <n>] [--snapshot <bmp> [--depth <n>] [--steps <n>] [--keys <keys>]]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#endif
    opt.zoom = 100;
    opt.depth = 1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--config") == 0 && v) { opt.config_path = v; i++; }
        else if (strcmp(a, "--out") == 0 && v) { opt.out_device = v; i++; }
        else if (strcmp(a, "--seed") == 0 && v) { opt.seed = strtoul(v, NULL, 10); i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--depth") == 0 && v) { opt.depth = atoi(v); i++; }
        else if (strcmp(a, "--steps") == 0 && v) { opt.steps = atoi(v); i++; }
        else if (strcmp(a, "--keys") == 0 && v) { opt.keys = v; i++; }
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

/* ---- 描画先（skjar-type と同じやり方。タッチは、終わるボタンだけに使う） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Rogue");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Rogue", SCREEN_W, SCREEN_H, opt.zoom, true, true);
    if (!disp)
        return -1;
    lv_windows_acquire_pointer_indev(disp);
    return 0;
}

static void restore_console(void) {}

#else /* fbdev */

static int vt_fd = -1;

/* 仮想端末をグラフィックモードにして、コンソールの文字やカーソルがゲームの上に描かれないようにする */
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

/* ---- 最高点のファイル ---- */

static const char *config_file(void)
{
    static char path[700];
    if (opt.config_path) {
        snprintf(path, sizeof path, "%s", opt.config_path);
        return path;
    }
    /* skjar-ui の設定（ui.conf）と同じフォルダ。なければ作る（2 段まで） */
    settings_load(NULL);
    char parent[600];
    snprintf(parent, sizeof parent, "%s", settings_dir());
    char *last = strrchr(parent, SEP[0]);
    if (last) {
        *last = '\0';
        MKDIR(parent);
    }
    MKDIR(settings_dir());
    snprintf(path, sizeof path, "%s" SEP "rogue.conf", settings_dir());
    return path;
}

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
    rogue_view_poll();
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }

    uint32_t seed = opt.seed ? (uint32_t)opt.seed : (uint32_t)platform_now_ms() * 2654435761u + 12345u;
    if (opt.snapshot && !opt.seed)
        seed = 20261211u;
    /* 確認用の画面の写しでは、音を出さず、最高点のファイルを読み書きしない */
    if (!opt.snapshot && !snd_open(opt.out_device))
        fprintf(stderr, "cannot play sound, starting without it\n");
    rogue_view_create(lv_screen_active(), opt.snapshot ? NULL : config_file(), seed, request_quit);

    int result = 0;
    if (opt.snapshot) {
        rogue_view_demo(opt.depth, opt.steps);
        for (const char *k = opt.keys; k && *k; k++)
            rogue_view_press(*k == '~' ? KEYS_ESC : *k == '!' ? KEYS_ENTER : (uint32_t)(unsigned char)*k);
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else {
        lv_timer_create(poll_cb, 16, NULL);
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (idle > 5)
                idle = 5;
            platform_sleep_ms(idle);
        }
    }

    snd_close();
    restore_console();
    return result;
}
