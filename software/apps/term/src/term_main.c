/*
 * skjar-term：ターミナル（software/apps/term/）。SSH でほかの機械に入るか、CM0 のシェルを、日本語も出る画面で使う。
 * 起動すると接続先を選ぶ画面を出す（前に繋いだ所、~/.ssh/config の Host、term.conf の host=、Local shell）。
 * tty1 のコンソールは日本語を出せないので、LVGL で字を描く端末を別に用意する（docs/design-decisions.md の 5.5 と
 * 同じ理由）。skjar-type などと同じく、タッチ UI（skjar-ui）とは別の実行ファイルで、コンソールか Apps タブから
 * 起動し、画面いっぱいに出す。シェルが終わると（exit、Ctrl+D）、アプリも終わる。
 *
 * 端末の中身は vt.c、描くのとキーは term_view.c、子のシェルは pty.c。
 *
 * 実機（fbdev）：/dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が出ている間は起動しない
 *   （フレームバッファのロックを取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓。Windows では ConPTY で cmd.exe を動かす（試すため）。
 *
 * 使い方：skjar-term [--ssh <user@host> | --local | --shell <command>] [--font <ttf>] [--size <px>] [--scrollback <lines>] [--config <path>]
 *                    [--look <name>] [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>]
 *                    [--zoom <percent>] [--snapshot <bmp> [--demo] [--scroll <lines>]] [--after <ms>] [--type <text>]
 *
 * 設定のファイル（skjar-ui の設定と同じフォルダの term.conf。1 行に 1 つ `名前=値`）：
 *   host=<user@host>     選ぶ画面に出す接続先（何行でも）。~/.ssh/config の Host も出る
 *   ssh=<command>        ssh のコマンド（初めは ssh。Linux では空白で区切って引数にする。例：ssh -o ServerAliveInterval=30）
 *   shell=<command>      Local shell で動かすシェル（初めはユーザーのログインシェル）
 *   font=<ttf>           字のフォント（初めは IPA ゴシック）
 *   size=<px>            字の大きさ（初めは 20。1920 × 480 に 192 × 24 字）
 *   scrollback=<lines>   遡って見られる行の数（初めは 2000）
 *
 * --ssh：選ぶ画面を出さず、すぐその接続先に繋ぐ（終わると選ぶ画面に戻る）。
 * --local：選ぶ画面を出さず、この機械のシェルを動かす（終わるとアプリも終わる）。--shell も同じで、動かすものを決める。
 * 前に繋いだ所は、term.conf と同じフォルダの term.hosts に書く（新しい順、20 まで）。
 * --look：確認用。ui.conf の look の代わりに、この見た目の色にする（plain glass steam sport cyber term）。
 * --snapshot：確認用。画面を BMP に書いて終わる。--demo を付けると、シェルを動かさずに、色や日本語、罫線を
 *   出した画面を書く。付けなければ、シェルを動かして --after の時間（ms。初めは 3000）たってから書く。
 * --scroll：確認用。--demo の画面を書く前に、その行の数だけ遡って見る（流れた行の出し方を見る）。
 * --type：確認用。シェルを動かして 1 秒たってから、この文字を打ったことにする（\n は Enter、\e は Esc）。
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define SEP "\\"
#else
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

#include "platform.h"
#include "hosts.h"
#include "settings.h"
#include "term_view.h"

#define SCREEN_W 1920
#define SCREEN_H 480

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;
    const char *vt_path;
    int zoom;
    const char *shell;
    const char *ssh;
    bool local;
    const char *font;
    int size;
    int scrollback;
    const char *config_path;
    int look;                   /* −1 なら ui.conf の look */
    const char *snapshot;
    bool demo;
    int scroll;
    int after_ms;
    const char *type;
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
            "usage: %s [--ssh <user@host> | --local | --shell <command>] [--font <ttf>] [--size <px>] [--scrollback <lines>] [--config <path>]\n"
            "          [--look <name>] [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>]\n"
            "          [--zoom <percent>] [--snapshot <bmp> [--demo] [--scroll <lines>]] [--after <ms>] [--type <text>]\n", argv0);
}

static const char *const look_names[LOOK_COUNT] = { "plain", "glass", "steam", "sport", "cyber", "term" };

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#endif
    opt.zoom = 100;
    opt.after_ms = 3000;
    opt.look = -1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--shell") == 0 && v) { opt.shell = v; i++; }
        else if (strcmp(a, "--ssh") == 0 && v) { opt.ssh = v; i++; }
        else if (strcmp(a, "--local") == 0) { opt.local = true; }
        else if (strcmp(a, "--font") == 0 && v) { opt.font = v; i++; }
        else if (strcmp(a, "--size") == 0 && v) { opt.size = atoi(v); i++; }
        else if (strcmp(a, "--scrollback") == 0 && v) { opt.scrollback = atoi(v); i++; }
        else if (strcmp(a, "--config") == 0 && v) { opt.config_path = v; i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--demo") == 0) { opt.demo = true; }
        else if (strcmp(a, "--scroll") == 0 && v) { opt.scroll = atoi(v); i++; }
        else if (strcmp(a, "--after") == 0 && v) { opt.after_ms = atoi(v); i++; }
        else if (strcmp(a, "--type") == 0 && v) { opt.type = v; i++; }
        else if (strcmp(a, "--look") == 0 && v) {
            for (int k = 0; k < LOOK_COUNT; k++)
                if (strcmp(v, look_names[k]) == 0)
                    opt.look = k;
            if (opt.look < 0) {
                fprintf(stderr, "--look must be plain, glass, steam, sport, cyber or term\n");
                return -1;
            }
            i++;
        }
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
    if (opt.size && (opt.size < 10 || opt.size > 80)) {
        fprintf(stderr, "--size must be between 10 and 80\n");
        return -1;
    }
    if (opt.demo && !opt.snapshot) {
        fprintf(stderr, "--demo needs --snapshot\n");
        return -1;
    }
    return 0;
}

/* ---- 描画先（skjar-agent と同じやり方） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Terminal");
    if (opt.zoom != 100)
        lv_sdl_window_set_zoom(disp, opt.zoom / 100.0f);
    lv_sdl_mouse_create();
    return 0;
}

static void restore_console(void) {}

#elif defined(SKJAR_UI_WINDOWS)

static int create_display(void)
{
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Terminal", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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
    lv_indev_delete(indev);     /* キーボードは keys_source.c が自分で読む。マウスは使わない */
}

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

/* ---- 設定のファイル ---- */

static char conf_shell[512];
static char conf_ssh[512];
static char conf_font[600];
static int conf_size, conf_scrollback = -1;

static void load_config(void)
{
    char path[700];
    if (opt.config_path)
        snprintf(path, sizeof path, "%s", opt.config_path);
    else
        snprintf(path, sizeof path, "%s" SEP "term.conf", settings_dir());
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[800];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "host=", 5) == 0)
            hosts_add(line + 5);
        else if (strncmp(line, "ssh=", 4) == 0)
            snprintf(conf_ssh, sizeof conf_ssh, "%s", line + 4);
        else if (strncmp(line, "shell=", 6) == 0)
            snprintf(conf_shell, sizeof conf_shell, "%s", line + 6);
        else if (strncmp(line, "font=", 5) == 0)
            snprintf(conf_font, sizeof conf_font, "%s", line + 5);
        else if (strncmp(line, "size=", 5) == 0)
            conf_size = atoi(line + 5);
        else if (strncmp(line, "scrollback=", 11) == 0)
            conf_scrollback = atoi(line + 11);
    }
    fclose(f);
}

/* ---- 確認用 ---- */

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

static void feed(const char *s)
{
    term_view_feed(s, strlen(s));
}

/* シェルの代わりに、色・日本語・罫線を出す */
static void run_demo(void)
{
    feed("\x1b[1;32mpi@skjar\x1b[0m:\x1b[1;34m~\x1b[0m$ ls --color\r\n"
         "\x1b[1;34mDocuments\x1b[0m  \x1b[1;34mMusic\x1b[0m  \x1b[1;32mbuild.sh\x1b[0m  notes.md  "
         "\x1b[1;35mphoto.png\x1b[0m  日本語のファイル.txt\r\n");
    feed("\x1b[1;32mpi@skjar\x1b[0m:\x1b[1;34m~\x1b[0m$ cat 日本語のファイル.txt\r\n"
         "SKJÁR のターミナルです。全角の字は 2 セル、半角は 1 セル。ｶﾀｶﾅ（半角）も出ます。\r\n");
    feed("\x1b[1;32mpi@skjar\x1b[0m:\x1b[1;34m~\x1b[0m$ ./colors.sh\r\n");
    for (int i = 0; i < 16; i++) {
        char b[48];
        snprintf(b, sizeof b, "\x1b[48;5;%dm  %2d  ", i, i);
        feed(b);
    }
    feed("\x1b[0m\r\n");
    for (int i = 16; i < 232; i += 3) {
        char b[32];
        snprintf(b, sizeof b, "\x1b[48;5;%dm  ", i);
        feed(b);
    }
    feed("\x1b[0m\r\n");
    for (int i = 0; i < 96; i++) {
        char b[48];
        int r = i * 255 / 95;
        snprintf(b, sizeof b, "\x1b[48;2;%d;%d;%dm ", r, 255 - r, 128);
        feed(b);
    }
    feed("\x1b[0m\r\n");
    feed("\x1b[1mbold\x1b[0m \x1b[2mdim\x1b[0m \x1b[4munderline\x1b[0m \x1b[7m inverse \x1b[0m "
         "\x1b[9mstrike\x1b[0m \x1b[31mred \x1b[1mbright\x1b[0m \x1b[38;2;255;171;66mamber 24-bit\x1b[0m\r\n");
    feed("┌─────────┬──────────┐ ╔═══════╗ ┏━━━━━━━┓ ╭───────╮  ▁▂▃▄▅▆▇█  ░▒▓█  ▖▗▘▙▚▛▜▝▞▟\r\n"
         "│ CPU 42% │ 温度 51C │ ║  dbl  ║ ┃  hvy  ┃ │  arc  │  \x1b[32m████████\x1b[33m████\x1b[31m██\x1b[0m\r\n"
         "├─────────┼──────────┤ ╠═══════╣ ┣━━━━━━━┫ ╰───────╯\r\n"
         "│ MEM 128M│ 空き 300M│ ╚═══════╝ ┗━━━━━━━┛\r\n"
         "└─────────┴──────────┘\r\n");
    feed("\x1b(0lqqqqqk\x1b(B DEC graphics: \x1b(0x\x1b(B ok \x1b(0x\x1b(B  \x1b(0mqqqqqj\x1b(B\r\n");
    feed("\x1b[1;32mpi@skjar\x1b[0m:\x1b[1;34m~\x1b[0m$ ");
}

/* --type の文字を、エスケープを解いて打つ */
static void type_cb(lv_timer_t *t)
{
    char buf[1024];
    size_t n = 0;
    for (const char *p = opt.type; *p && n < sizeof buf - 1; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            buf[n++] = *p == 'n' ? '\r' : *p == 'e' ? 0x1B : *p == 't' ? '\t' : *p;
        } else {
            buf[n++] = *p;
        }
    }
    term_view_type(buf, n);
    lv_timer_delete(t);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    term_view_poll();
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, on_signal);
#endif

    settings_load(NULL);
    {
        /* term.conf と同じフォルダ（--config のときは、そのファイルのあるフォルダ） */
        char recent[700];
        snprintf(recent, sizeof recent, "%s" SEP "term.hosts", settings_dir());
        if (opt.config_path) {
            snprintf(recent, sizeof recent, "%s", opt.config_path);
            char *cut = strrchr(recent, SEP[0]);
            char *slash = strrchr(recent, '/');
            if (slash && (!cut || slash > cut))
                cut = slash;
            snprintf(cut ? cut + 1 : recent, sizeof recent - (size_t)(cut ? cut + 1 - recent : 0), "term.hosts");
        }
        hosts_load(recent, NULL);
    }
    load_config();

    term_options_t to;
    memset(&to, 0, sizeof to);
    to.shell = opt.shell ? opt.shell : conf_shell[0] ? conf_shell : NULL;
    to.font = opt.font ? opt.font : conf_font[0] ? conf_font : NULL;
    to.font_px = opt.size ? opt.size : conf_size >= 10 && conf_size <= 80 ? conf_size : 20;
    to.scrollback = opt.scrollback > 0 ? opt.scrollback : conf_scrollback >= 0 ? conf_scrollback : 2000;
    to.look = opt.look >= 0 ? (look_t)opt.look : settings()->look;
    to.pick = !opt.local && !opt.shell;
    to.connect = opt.ssh;
    to.ssh = conf_ssh[0] ? conf_ssh : NULL;
    to.demo = opt.demo;
    to.quit = request_quit;

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }
    term_view_create(lv_screen_active(), &to);

    int result = 0;
    if (opt.demo) {
        if (opt.scroll > 0) {
            /* 流れた行を作ってから遡る */
            for (int i = 1; i <= 60; i++) {
                char b[64];
                snprintf(b, sizeof b, "scrollback line %d  行 %d\r\n", i, i);
                feed(b);
            }
        }
        run_demo();
        if (opt.scroll > 0)
            term_view_scroll(opt.scroll);
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else {
        lv_timer_create(poll_cb, 10, NULL);
        if (opt.type)
            lv_timer_create(type_cb, 1000, NULL);
        const uint32_t start_ms = lv_tick_get();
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
    }

    term_view_close();
    restore_console();
    return result;
}
