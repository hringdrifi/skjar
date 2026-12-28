/*
 * skjar-muse：Meta の個人エージェント Muse と、SKJÁR から話すアプリ（software/apps/muse/）。
 *
 * Muse とは Muse Gadget SDK のサービス（musegadget）がつなぎ、このアプリは橋渡し（bridge/muse_bridge.py）を
 * 子プロセスで動かして話す（muse_link.c）。橋渡しのコマンドは、--bridge、環境変数 SKJAR_MUSE_BRIDGE、
 * 決まった場所（実機だけ）の順に探す。--demo なら、つながずに決まった会話を流す（demo.c）。
 * 画面は muse_view.c、線は stroke.c、会話の点と見出しは road.c。
 *
 * 実機（fbdev）：skjar-ui と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで試す。
 *
 * 使い方：skjar-muse [--bridge <command>] [--demo] [--font <ttf>] [--sway <px>] [--speed <n>]
 *                    [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                    [--tone <hz>] [--snapshot <bmp>] [--keys <keys>] [--after <ms>]
 *
 * --snapshot：確認用。--after の時間（ms）だけ動かしてから、画面を BMP に書いて終わる。
 * --tone：確認用。「話す」のとき、マイクの代わりに決まった高さの音を使う。
 * --keys：確認用。キーを 0.4 秒に 1 つずつ打ったことにする。\n は Enter、\t は Tab、\e は Esc、
 *   \T は Shift+Tab、\N は Ctrl+N、\K は Ctrl+T、\u \d \l \r は ↑ ↓ ← →、\b は Backspace、\w は何も打たずに 1 つ分待つ。続いた文字はまとめて打つ。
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

#include "demo.h"
#include "keys_source.h"
#include "muse_ime.h"
#include "muse_link.h"
#include "muse_view.h"
#include "platform.h"
#include "settings.h"
#include "voice.h"

#define SCREEN_W 1920
#define SCREEN_H 480

#if !defined(_WIN32)
#define DEFAULT_BRIDGE "/opt/musegadget/venv/bin/python -I /usr/local/lib/skjar/muse_bridge.py"
#else
#define DEFAULT_BRIDGE NULL
#endif

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *bridge;         /* 橋渡しを起動するコマンド */
    bool demo;
    const char *font;           /* 日本語のフォント。NULL なら決まった場所を探す */
    double tone;                /* 0 なら本物のマイク */
    float sway, speed;          /* 線の揺れの幅（px）と速さ */
    const char *snapshot;
    const char *keys;
    int after_ms;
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
            "usage: %s [--bridge <command>] [--demo] [--font <ttf>] [--sway <px>] [--speed <n>]\n"
            "          [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]\n"
            "          [--tone <hz>] [--snapshot <bmp>] [--keys <keys>] [--after <ms>]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#endif
    opt.zoom = 100;
    opt.after_ms = 5000;
    opt.sway = 16;
    opt.speed = 1.2f;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--bridge") == 0 && v) { opt.bridge = v; i++; }
        else if (strcmp(a, "--demo") == 0) { opt.demo = true; }
        else if (strcmp(a, "--font") == 0 && v) { opt.font = v; i++; }
        else if (strcmp(a, "--sway") == 0 && v) { opt.sway = (float)atof(v); i++; }
        else if (strcmp(a, "--speed") == 0 && v) { opt.speed = (float)atof(v); i++; }
        else if (strcmp(a, "--tone") == 0 && v) { opt.tone = atof(v); i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--keys") == 0 && v) { opt.keys = v; i++; }
        else if (strcmp(a, "--after") == 0 && v) { opt.after_ms = atoi(v); i++; }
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
    if (!(opt.sway >= 0 && opt.sway <= 32) || !(opt.speed >= 0 && opt.speed <= 6)) {
        fprintf(stderr, "--sway must be between 0 and 32, --speed between 0 and 6\n");
        return -1;
    }
    return 0;
}

/* ---- 描画先（skjar-ui の main.c と同じやり方） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Muse");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Muse", SCREEN_W, SCREEN_H, opt.zoom, true, true);
    if (!disp)
        return -1;
    lv_windows_acquire_pointer_indev(disp);
    return 0;
}

static void restore_console(void) {}

#else /* fbdev */

static int vt_fd = -1;

/* 仮想端末をグラフィックモードにして、コンソールの文字やカーソルがアプリの上に描かれないようにする。
 * 終わるときに文字のモードへ戻すと、コンソールが描き直される */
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

/* skjar-ui が出ている間は起動しない。skjar-ui と同じく、フレームバッファのファイルに flock を掛ける
 * （fd は終わるまで開いたまま） */
static bool lock_framebuffer(void)
{
    int fd = open(opt.fb_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return true;    /* 開けないなら、このあと lv_linux_fbdev_set_file が知らせる */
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
    /* 余白や角の丸みを PC の窓と同じにする（skjar-ui の main.c と同じ理由） */
    lv_display_set_dpi(disp, LV_DPI_DEF);
    static const lv_display_rotation_t rot[] = {
        LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90, LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_270,
    };
    lv_display_set_rotation(disp, rot[opt.rotate / 90]);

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
    /* 32 ビット、上から下（高さを負にする） */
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
    keys_source_poll();
    if (opt.demo)
        demo_poll();
    else {
        muse_link_poll();
        voice_poll();
    }
    muse_view_poll();
}

/* --keys：次の 1 つを打ったことにする */
static void keys_cb(lv_timer_t *t)
{
    static const char *next;
    if (!next)
        next = opt.keys;
    if (!*next) {
        lv_timer_delete(t);
        return;
    }
    uint32_t key = (uint32_t)(unsigned char)*next++;
    if (key == '\\' && *next) {
        switch (*next++) {
        case 'n': key = KEYS_ENTER; break;
        case 't': key = KEYS_TAB; break;
        case 'T': key = KEYS_TAB | KEYS_SHIFT; break;
        case 'J': key = (uint32_t)'j' | KEYS_CTRL; break;
        case 'N': key = (uint32_t)'n' | KEYS_CTRL; break;
        case 'S': key = (uint32_t)'s' | KEYS_CTRL; break;
        case 'D': key = (uint32_t)'d' | KEYS_CTRL; break;
        case 'R': key = (uint32_t)'r' | KEYS_CTRL; break;
        case 'K': key = (uint32_t)'t' | KEYS_CTRL; break;
        case 'e': key = KEYS_ESC; break;
        case 'u': key = KEYS_UP; break;
        case 'd': key = KEYS_DOWN; break;
        case 'l': key = KEYS_LEFT; break;
        case 'r': key = KEYS_RIGHT; break;
        case 'b': key = KEYS_BACKSPACE; break;
        case 'w': return;
        default: key = '\\'; break;
        }
        muse_view_key(key);
        return;
    }
    muse_view_key(key);
    while (*next && *next != '\\')
        muse_view_key((uint32_t)(unsigned char)*next++);
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;

    if (!opt.bridge)
        opt.bridge = getenv("SKJAR_MUSE_BRIDGE");
    if (!opt.bridge || !*opt.bridge)
        opt.bridge = DEFAULT_BRIDGE;
    if (!opt.bridge)
        opt.demo = true;        /* PC の窓で、つなぐ先を決めていないとき */

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }

    static const muse_actions_t live_actions = {
        .send = muse_link_send,
        .interrupt = muse_link_interrupt,
        .talk = voice_start,
        .talk_end = voice_end,
        .older = muse_link_older,
        .chat = muse_link_chat,
        .rename = muse_link_rename,
        .forget = muse_link_forget,
        .quit = request_quit,
    };
    static const muse_actions_t demo_actions = {
        .send = demo_send,
        .approve = demo_approve,
        .interrupt = demo_interrupt,
        .next = demo_next,
        .quit = request_quit,
    };
    voice_use_tone(opt.tone);
    settings_load(NULL);        /* 辞書と、覚えた候補を置くフォルダ（日本語入力） */
    muse_view_create(lv_screen_active(), opt.font, opt.demo ? &demo_actions : &live_actions,
                     opt.sway, opt.speed);
    if (!opt.demo)
        muse_link_open(opt.bridge);
    keys_source_open(lv_display_get_default(), muse_view_key);
    keys_source_set_editor(true);
    keys_source_suppress_repeat(true);
    keys_source_enable(true);

    lv_timer_create(poll_cb, 10, NULL);
    if (opt.keys)
        lv_timer_create(keys_cb, 400, NULL);

    int result = 0;
    const uint32_t start_ms = lv_tick_get();
    /* 窓を閉じると表示がなくなる（Windows のドライバ） */
    while (!quit && lv_display_get_default() != NULL) {
        if (opt.snapshot && lv_tick_elaps(start_ms) >= (uint32_t)opt.after_ms) {
            result = write_snapshot(opt.snapshot);
            break;
        }
        uint32_t idle = lv_timer_handler();
        if (idle > 10)
            idle = 10;
        platform_sleep_ms(idle);
    }

    if (!opt.demo) {
        voice_close();
        muse_link_close();
    }
    muse_ime_close();
    keys_source_enable(false);      /* キーボードの独り占めを解く */
    restore_console();
    return result;
}
