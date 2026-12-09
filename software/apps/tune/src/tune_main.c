/*
 * skjar-tune：楽器のチューナー（クロマチック）。マイク（ICS-43434）で音を聴き、一番近い音名と、そこからのずれ（セント）を
 * 針のメーターで見せる。見た目は、ラックに積むオーディオ機器の前面パネル（tune_view.c）。
 * タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール（サイバーデッキモード）から起動し、画面いっぱいに出す。
 * Esc か、右下の電源のボタン（タッチ）で終わり、コンソール（タッチ UI の Apps タブから起動したときは UI）に戻る。
 *
 * 音の高さを測るのは pitch.c（YIN）、マイクは mic.c（Linux は arecord、Windows は waveIn）。
 *
 * 実機（fbdev）：skjar-run と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、PC の既定のマイクで聴く。
 *
 * 使い方：skjar-tune [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                    [--config <path>] [--device <alsa>] [--tone <hz>] [--snapshot <bmp>]
 *
 * --device：録音のデバイス（arecord の -D。既定は /etc/asound.conf の既定）。
 * --tone：マイクの代わりに、決まった高さの音（倍音つき）を作って聴かせる（確認用）。
 * --snapshot：確認用。2 秒分を動かした画面を BMP に書いて終わる（--tone がなければ 110.5 Hz を聴かせる）。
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
#include "mic.h"
#include "pitch.h"
#include "platform.h"
#include "settings.h"
#include "tune_view.h"

#define SCREEN_W 1920
#define SCREEN_H 480
#define TICK_MS  16             /* 画面を進める間隔 */
#define MEASURE_MS 33           /* 音の高さを測る間隔 */
#define GATE_DB  -54.0          /* これより小さい音は測らない（dBFS） */

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* タッチ（ボタン用）。NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *config_path;    /* 基準の A4 のファイル。NULL なら skjar-ui の設定と同じフォルダの tune.conf */
    const char *device;         /* 録音のデバイス（arecord の -D） */
    double tone;                /* 0 でなければ、マイクの代わりにこの高さの音を作る */
    const char *snapshot;       /* 確認用：少し動かした画面を BMP に書いて終わる */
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
            "          [--config <path>] [--device <alsa>] [--tone <hz>] [--snapshot <bmp>]\n", argv0);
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
        else if (strcmp(a, "--config") == 0 && v) { opt.config_path = v; i++; }
        else if (strcmp(a, "--device") == 0 && v) { opt.device = v; i++; }
        else if (strcmp(a, "--tone") == 0 && v) { opt.tone = atof(v); i++; }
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
    if (opt.tone != 0.0 && (opt.tone < PITCH_MIN_HZ || opt.tone > PITCH_MAX_HZ)) {
        fprintf(stderr, "--tone must be between %.0f and %.0f\n", PITCH_MIN_HZ, PITCH_MAX_HZ);
        return -1;
    }
    return 0;
}

/* ---- 描画先（skjar-type と同じやり方。タッチは、ボタンだけに使う） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Tune");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Tune", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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

/* ---- 基準の A4 のファイル ---- */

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
    snprintf(path, sizeof path, "%s" SEP "tune.conf", settings_dir());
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

/* ---- 聴く ---- */

static pitch_t pitch;
static bool mic_ok;
static uint32_t since_measure;

/* マイクから読めるだけ読んで、MEASURE_MS ごとに測る */
static void listen_step(uint32_t dt_ms)
{
    static int16_t chunk[4096];
    if (mic_ok) {
        int n;
        uint32_t give = dt_ms;
        while ((n = mic_read(chunk, (int)(sizeof chunk / sizeof chunk[0]), give)) > 0) {
            pitch_push(&pitch, chunk, n);
            give = 0;
        }
        if (n < 0) {
            mic_ok = false;
            mic_close();
            tune_view_set_status("MIC STOPPED");
        }
    }
    since_measure += dt_ms;
    if (since_measure >= MEASURE_MS) {
        since_measure = 0;
        pitch_result_t r = pitch_estimate(&pitch, GATE_DB);
        tune_view_feed(&r);
    }
    tune_view_step(dt_ms);
}

static uint32_t last_tick;

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    tune_view_poll();
    uint32_t now = lv_tick_get();
    uint32_t dt = now - last_tick;
    last_tick = now;
    listen_step(dt);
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

    /* 確認用の画面の写しでは、基準の A4 のファイルを読み書きしない */
    tune_view_create(lv_screen_active(), opt.snapshot ? NULL : config_file(), request_quit);
    pitch_init(&pitch);

    if (opt.snapshot && opt.tone == 0.0)
        opt.tone = 110.5;
    if (opt.tone != 0.0) {
        mic_open_tone(opt.tone);
        mic_ok = true;
    } else {
        mic_ok = mic_open(opt.device);
        if (!mic_ok)
            tune_view_set_status("NO MICROPHONE");
    }

    int result = 0;
    if (opt.snapshot) {
        /* 2 秒分を、決まった刻みで進める（針が落ち着くまで） */
        for (int i = 0; i < 2000 / TICK_MS; i++)
            listen_step(TICK_MS);
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else {
        last_tick = lv_tick_get();
        lv_timer_create(tick_cb, TICK_MS, NULL);
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (idle > 5)
                idle = 5;
            platform_sleep_ms(idle);
        }
    }

    mic_close();
    restore_console();
    return result;
}
