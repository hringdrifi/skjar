/*
 * skjar-write：ワープロ。日本語（ローマ字 → かな → 漢字）で文章を書き、Markdown のファイルに保存する。
 * タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール（サイバーデッキモード）か、タッチ UI の
 * Apps タブから起動し、画面いっぱいに出す。Esc か Quit のボタンで終わる。
 *
 * コンソールでは物理キーが CM0 に届いている（HID over I²C）ので、RP2040 とのやり取り（UART）は使わない。
 * 画面と操作は editor.c、表示は layout.c、変換は kkc.c、キーは software/common/ の keys_source.c。
 *
 * 実機（fbdev）：skjar-ui と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（同じ画面に 2 つ描かないよう、フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで試す。
 *
 * 使い方：skjar-write [<file>] [--dir <folder>] [--dict <SKK-JISYO>] [--font <ttf>] [--size <px>]
 *                     [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>]
 *                     [--zoom <percent>] [--snapshot <bmp> [--keys <script>]]
 *
 * --snapshot：確認用。設定を読み書きせず、--keys の打ち方をしてから、画面を BMP に書いて終わる。
 * --keys：打つキーの並び。字はそのまま、ほかは {enter} {space} {bs} {esc} {tab} {left} {right} {up} {down}
 *   {home} {end} {pgup} {pgdn} {del}。{S-left} は Shift、{C-s} は Ctrl を押しながら。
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

#include "editor.h"
#include "keys_source.h"
#include "platform.h"
#include "settings.h"

#define SCREEN_W 1920
#define SCREEN_H 480

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *snapshot;       /* 確認用：画面を BMP に書いて終わる */
    const char *keys;           /* --snapshot の前に打つキー */
    editor_options_t editor;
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
            "usage: %s [<file>] [--dir <folder>] [--dict <SKK-JISYO>] [--font <ttf>] [--size <px>]\n"
            "          [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>]\n"
            "          [--zoom <percent>] [--snapshot <bmp> [--keys <script>]]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#endif
    opt.zoom = 100;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--dir") == 0 && v) { opt.editor.docs_dir = v; i++; }
        else if (strcmp(a, "--dict") == 0 && v) { opt.editor.dict_path = v; i++; }
        else if (strcmp(a, "--font") == 0 && v) { opt.editor.font_path = v; i++; }
        else if (strcmp(a, "--size") == 0 && v) { opt.editor.font_px = atoi(v); i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--keys") == 0 && v) { opt.keys = v; i++; }
        else if (a[0] != '-' && !opt.editor.open_path) { opt.editor.open_path = a; }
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

/* ---- 描画先（skjar-type の type_main.c と同じやり方） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Write");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Write", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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

/* ---- 確認用：決まったキーを打って、画面を BMP に書く ---- */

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

static const struct {
    const char *name;
    uint32_t key;
} named_keys[] = {
    {"enter", KEYS_ENTER}, {"space", ' '}, {"bs", KEYS_BACKSPACE}, {"esc", KEYS_ESC}, {"tab", KEYS_TAB},
    {"left", KEYS_LEFT}, {"right", KEYS_RIGHT}, {"up", KEYS_UP}, {"down", KEYS_DOWN},
    {"home", KEYS_HOME}, {"end", KEYS_END}, {"pgup", KEYS_PGUP}, {"pgdn", KEYS_PGDN}, {"del", KEYS_DELETE},
};

static void play_keys(const char *script)
{
    for (const char *p = script; *p; p++) {
        const char *close = *p == '{' ? strchr(p, '}') : NULL;
        if (!close) {
            editor_key((uint32_t)(unsigned char)*p);
            continue;
        }
        char name[16];
        size_t n = (size_t)(close - p - 1);
        uint32_t mods = 0;
        if (n >= sizeof name)
            n = sizeof name - 1;
        memcpy(name, p + 1, n);
        name[n] = '\0';
        const char *key = name;
        while (key[0] && key[1] == '-') {
            mods |= key[0] == 'C' ? KEYS_CTRL : key[0] == 'S' ? KEYS_SHIFT : 0;
            key += 2;
        }
        uint32_t code = key[0] && !key[1] ? (uint32_t)(unsigned char)key[0] : 0;
        for (size_t i = 0; i < sizeof named_keys / sizeof named_keys[0]; i++) {
            if (strcmp(named_keys[i].name, key) == 0)
                code = named_keys[i].key;
        }
        if (code)
            editor_key(code | mods);
        else
            fprintf(stderr, "--keys: unknown key {%s}\n", name);
        p = close;
    }
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    editor_poll();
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

    /* 設定（write.conf）と覚えた候補は、skjar-ui の設定（ui.conf）と同じフォルダ。
     * 確認用の画面の写しでは、読み書きしない */
    if (!opt.snapshot) {
        settings_load(NULL);
        opt.editor.data_dir = settings_dir();
    }
    editor_create(lv_screen_active(), &opt.editor, request_quit);

    int result = 0;
    if (opt.snapshot) {
        if (opt.keys)
            play_keys(opt.keys);
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else {
        lv_timer_create(poll_cb, 10, NULL);
        /* 窓を閉じると表示がなくなる（Windows のドライバ） */
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (idle > 10)
                idle = 10;
            platform_sleep_ms(idle);
        }
        editor_close();
    }

    restore_console();
    return result;
}
