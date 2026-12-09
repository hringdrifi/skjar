/*
 * skjar-noise：騒音計。内蔵のマイク（ICS-43434）で、まわりの音の大きさを dB で測る。
 * タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール（サイバーデッキモード）か、タッチ UI の Apps タブから起動し、
 * 画面いっぱいに出す。Esc か、左上の × のボタン（タッチ）で終わる。
 *
 * - 音はマイクから 48 kHz・16 ビット・モノラルで読む（mic.c。実機は arecord、Windows は waveIn）。
 * - 測るのは level.c（A・C・Z の重み、Fast / Slow、最大・最小・Leq）。画面は noise_view.c。
 * - dB SPL ＝ dBFS ＋ 120（ICS-43434 は 94 dB SPL で −26 dBFS）。--offset で変えられる（較正用）。
 *   PC のマイクは感度がわからないので、PC で出る値は目安にもならない（動きを見るだけ）。
 *
 * 実機（fbdev）：skjar-run と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開く。
 *
 * 使い方：skjar-noise [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                     [--device <alsa>] [--offset <dB>] [--weight A|C|Z] [--slow]
 *                     [--simulate] [--snapshot <bmp>]
 *
 * --device：arecord の -D（初期値はなし＝既定の録音デバイス。/etc/asound.conf がマイクの左のスロットにする）。
 * --offset：dBFS に足す値（初期値 120）。較正器（94 dB、1 kHz）を当てて、94.0 と出るように合わせる。
 * --simulate：マイクの代わりに、作った音（静かな部屋 → 話し声 → 大きな音 → 換気扇、の 20 秒のくり返し）を測る。
 * --snapshot：確認用。--simulate の音を 128 秒ぶん測った画面を BMP に書いて終わる。
 */
#include <math.h>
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

#include "level.h"
#include "mic.h"
#include "noise_view.h"
#include "platform.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SCREEN_W 1920
#define SCREEN_H 480

#define POLL_MS     20
#define READ_MAX    4800        /* 1 回に読むサンプルの上限（0.1 秒） */
#define SNAPSHOT_MS 128000

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* タッチ（ボタン用）。NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *device;         /* arecord の -D */
    double offset;
    level_weight_t weight;
    bool slow;
    bool simulate;
    const char *snapshot;
} options_t;

static volatile sig_atomic_t quit;
static options_t opt;
static level_t level;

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
            "          [--device <alsa>] [--offset <dB>] [--weight A|C|Z] [--slow]\n"
            "          [--simulate] [--snapshot <bmp>]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#endif
    opt.zoom = 100;
    opt.offset = LEVEL_OFFSET_ICS43434;
    opt.weight = LEVEL_A;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--device") == 0 && v) { opt.device = v; i++; }
        else if (strcmp(a, "--offset") == 0 && v) { opt.offset = atof(v); i++; }
        else if (strcmp(a, "--weight") == 0 && v) {
            opt.weight = (v[0] == 'C' || v[0] == 'c') ? LEVEL_C : (v[0] == 'Z' || v[0] == 'z') ? LEVEL_Z : LEVEL_A;
            i++;
        }
        else if (strcmp(a, "--slow") == 0) { opt.slow = true; }
        else if (strcmp(a, "--simulate") == 0) { opt.simulate = true; }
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

/* ---- 描画先（skjar-run と同じやり方。タッチはボタンに使う） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Sound level");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Sound level", SCREEN_W, SCREEN_H, opt.zoom, true, true);
    if (!disp)
        return -1;
    lv_windows_acquire_pointer_indev(disp);
    return 0;
}

static void restore_console(void) {}

#else /* fbdev */

static int vt_fd = -1;

/* 仮想端末をグラフィックモードにして、コンソールの文字やカーソルが画面の上に描かれないようにする */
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

/* ---- 作った音（--simulate、--snapshot） ---- */

static uint64_t sim_samples;
static uint32_t sim_rand = 20261209u;
static double sim_lp;

static double sim_uniform(void)
{
    sim_rand = sim_rand * 1664525u + 1013904223u;
    return ((sim_rand >> 8) + 0.5) / 16777216.0;
}

static double sim_gauss(void)
{
    return sqrt(-2.0 * log(sim_uniform())) * cos(2.0 * M_PI * sim_uniform());
}

/* t 秒の、作る音の大きさ（dB SPL）。20 秒のくり返し */
static double sim_level(double t)
{
    double p = fmod(t, 20.0);
    if (p < 6.0)                                    /* 静かな部屋 */
        return 37.0 + 2.0 * sin(t * 0.9);
    if (p < 12.0) {                                 /* 話し声：音節ごとに上下する */
        double syl = 0.5 + 0.5 * sin(2.0 * M_PI * 3.7 * t) * sin(2.0 * M_PI * 0.45 * t);
        return 52.0 + 16.0 * syl;
    }
    if (p < 14.0)                                   /* 大きな音（ドアが閉まる、など）が減っていく */
        return 92.0 - 22.0 * (p - 12.0);
    return 47.0 + 1.0 * sin(t * 2.3);               /* 換気扇 */
}

static int sim_read(int16_t *out, int n)
{
    for (int i = 0; i < n; i++, sim_samples++) {
        double t = (double)sim_samples / MIC_RATE;
        /* 2 乗の平均が、その dB になる白色雑音。1 次の低域通過で少し丸める（電力は c / (2 − c) 倍になるので戻す） */
        const double c = 0.35;
        double rms = sqrt(pow(10.0, (sim_level(t) - opt.offset) / 10.0) / 2.0) * 32768.0;
        sim_lp += c * (sim_gauss() * rms - sim_lp);
        double v = sim_lp / sqrt(c / (2.0 - c));
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return n;
}

/* ---- 音を読んで測る ---- */

static bool mic_ok;
static uint32_t last_read_ms;

static void pump(uint32_t now_ms)
{
    static int16_t buf[READ_MAX];
    uint32_t elapsed = now_ms - last_read_ms;
    last_read_ms = now_ms;
    if (opt.simulate) {
        int n = (int)((uint64_t)elapsed * MIC_RATE / 1000);
        while (n > 0) {
            int k = n < READ_MAX ? n : READ_MAX;
            level_feed(&level, buf, sim_read(buf, k));
            n -= k;
        }
        return;
    }
    if (!mic_ok)
        return;
    for (;;) {
        int n = mic_read(buf, READ_MAX, elapsed);
        if (n < 0) {
            fprintf(stderr, "the microphone stopped\n");
            mic_ok = false;
            noise_view_set_mic(false);
            return;
        }
        if (n == 0)
            break;
        level_feed(&level, buf, n);
        if (n < READ_MAX)
            break;
    }
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    pump(now);
    noise_view_poll();
    noise_view_tick(now);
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

    level_init(&level, MIC_RATE, opt.offset);
    level_set_weight(&level, opt.weight);
    if (opt.slow)
        level_set_time(&level, LEVEL_SLOW);
    noise_view_create(lv_screen_active(), &level, request_quit);

    int result = 0;
    if (opt.snapshot) {
        opt.simulate = true;
        for (uint32_t t = 0; t <= SNAPSHOT_MS; t += POLL_MS) {
            pump(t);
            noise_view_tick(t);
        }
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else {
        if (!opt.simulate) {
            mic_ok = mic_open(opt.device);
            if (!mic_ok)
                noise_view_set_mic(false);
        }
        last_read_ms = lv_tick_get();
        lv_timer_create(poll_cb, POLL_MS, NULL);
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (idle > 5)
                idle = 5;
            platform_sleep_ms(idle);
        }
        mic_close();
    }

    restore_console();
    return result;
}
