/*
 * skjar-recorder：マイク（ICS-43434）で録音し、.wav に保存して、一覧から鳴らす・消すアプリ。
 * タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール（サイバーデッキモード）から起動し、画面いっぱいに出す。
 * Esc か、左上の × のボタン（タッチ）で終わり、コンソール（タッチ UI の Apps タブから起動したときは UI）に戻る。
 * 録音中に終わると、そこまでを保存してから終わる。
 *
 * 画面と操作は recorder_view.c、マイクは mic.c（Linux は arecord、Windows は waveIn）、.wav は wav.c、
 * 録音の一覧は clips.c、直流取りとゲインは level.c。鳴らすのは common の platform_audio_play（aplay / PlaySound）。
 *
 * 実機（fbdev）：skjar-run と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで動かす。
 *
 * 使い方：skjar-recorder [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                        [--dir <path>] [--config <path>] [--device <alsa>] [--tone <hz>]
 *                        [--auto <seconds>] [--snapshot <bmp>]
 *
 * --dir：録音を置くフォルダ（既定はホームの Recordings）。--config：ゲインを覚えるファイル（既定は ui.conf と同じ
 *   フォルダの recorder.conf）。--device：arecord の -D（既定は /etc/asound.conf の既定の録音デバイス）。
 * --tone：確認用。マイクの代わりに、その高さの音（倍音つき）を録る（マイクのない PC で試す）。
 * --auto：確認用。起動してすぐ録音し、その秒数たったら止めて保存し、終わる。
 * --snapshot：確認用。画面を BMP に書いて終わる（--auto があれば、止める直前の録音中の画面）。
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

#include "clips.h"
#include "platform.h"
#include "recorder_view.h"
#include "settings.h"

#define SCREEN_W 1920
#define SCREEN_H 480

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* タッチ。NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *dir;            /* 録音を置くフォルダ。NULL ならホームの Recordings */
    const char *config_path;    /* ゲインを覚えるファイル。NULL なら skjar-ui の設定と同じフォルダの recorder.conf */
    const char *device;         /* arecord の -D */
    double tone_hz;             /* マイクの代わりに作る音の高さ（0 ならマイク） */
    double auto_s;              /* 起動してすぐ録音し、この秒数で止めて終わる（0 ならしない） */
    const char *snapshot;       /* 画面を BMP に書いて終わる */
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
            "          [--dir <path>] [--config <path>] [--device <alsa>] [--tone <hz>]\n"
            "          [--auto <seconds>] [--snapshot <bmp>]\n", argv0);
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
        else if (strcmp(a, "--dir") == 0 && v) { opt.dir = v; i++; }
        else if (strcmp(a, "--config") == 0 && v) { opt.config_path = v; i++; }
        else if (strcmp(a, "--device") == 0 && v) { opt.device = v; i++; }
        else if (strcmp(a, "--tone") == 0 && v) { opt.tone_hz = atof(v); i++; }
        else if (strcmp(a, "--auto") == 0 && v) { opt.auto_s = atof(v); i++; }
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
    if (opt.tone_hz < 0 || opt.tone_hz > 20000) {
        fprintf(stderr, "--tone must be between 0 and 20000\n");
        return -1;
    }
    if (opt.auto_s < 0 || opt.auto_s > 3600) {
        fprintf(stderr, "--auto must be between 0 and 3600\n");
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
    lv_sdl_window_set_title(disp, "SKJAR Recorder");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Recorder", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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

/* ---- ゲインを覚えるファイル ---- */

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
    snprintf(path, sizeof path, "%s" SEP "recorder.conf", settings_dir());
    return path;
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    recorder_view_poll();
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);   /* arecord が先に終わっても落ちない */
#endif

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }

    recorder_options_t ro = {
        .dir = opt.dir ? opt.dir : clips_default_dir(),
        .conf_path = config_file(),
        .mic_device = opt.device,
        .tone_hz = opt.tone_hz,
    };
    recorder_view_create(lv_screen_active(), &ro, request_quit);

    int result = 0;
    if (opt.snapshot && opt.auto_s <= 0) {
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else {
        if (opt.auto_s > 0)
            recorder_view_start();
        /* 10 ms ごとにマイクを読む（画面の描き直しは LVGL の周期） */
        lv_timer_create(poll_cb, 10, NULL);
        const uint32_t auto_ms = (uint32_t)(opt.auto_s * 1000.0);
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (auto_ms) {
                uint32_t rec = recorder_view_recording_ms();
                if (rec >= auto_ms || (rec == 0 && !recorder_view_is_recording())) {
                    if (opt.snapshot)
                        result = write_snapshot(opt.snapshot);
                    if (rec == 0) {
                        fprintf(stderr, "auto: the recording did not run\n");
                        result = 1;
                    }
                    break;
                }
            }
            if (idle > 5)
                idle = 5;
            platform_sleep_ms(idle);
        }
    }

    recorder_view_shutdown();
    restore_console();
    return result;
}
