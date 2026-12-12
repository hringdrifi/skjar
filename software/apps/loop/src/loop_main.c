/*
 * skjar-loop：音源を選べる 8 トラック、16〜128 ステップのグルーブボックス。
 * 音を作るのは engine.c、鳴らすのは audio_out.c（Linux は aplay、Windows は waveOut）、
 * 画面と操作は loop_view.c、保存は project.c、.wav は sample.c。
 *
 * 実機（fbdev）：skjar-tune と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、PC の既定のスピーカーとマイクを使う。
 *
 * 使い方：skjar-loop [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                      [--config <path>] [--dir <path>] [--device <alsa>] [--out <alsa>] [--tone <hz>] [--midi <port>] [--midi-in <port>]
 *                      [--snapshot <bmp>] [--keys <chars>] [--bounce <wav>] [--bars <n>]
 *
 * --config：プロジェクトのファイル（既定は skjar-ui の設定と同じフォルダの loop.conf）。
 * --dir：サンプルを読む・録った音を置くフォルダ（既定はホームの Recordings）。
 * --device：録音のデバイス（arecord の -D）。--out：再生のデバイス（aplay の -D）。
 * --tone：マイクの代わりに、決まった高さの音を録る（確認用）。
 * --snapshot：確認用。初めのパターンを鳴らしている画面を BMP に書いて終わる（プロジェクトは読まない）。
 * --keys：確認用。--snapshot の前に、この字を順にキーとして押す（"n" は Enter、"e" は Esc を \ の後ろに書く。例 "x\n/"）。
 * --bounce：プロジェクトを --bars 小節（既定 4）鳴らした音を .wav（48 kHz・16 ビット・ステレオ）に書いて終わる
 *   （画面は出さない。音を確かめるのと、曲を書き出すのに使う）。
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

#include "audio_out.h"
#include "midi_out.h"
#include "engine.h"
#include "loop_view.h"
#include "keys_source.h"
#include "link.h"
#include "serial_port.h"
#include "platform.h"
#include "project.h"
#include "sample.h"
#include "settings.h"

#define SCREEN_W 1920
#define SCREEN_H 480
#define TICK_MS  16

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* タッチ。NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *config_path;    /* プロジェクトのファイル。NULL なら skjar-ui の設定と同じフォルダの loop.conf */
    const char *dir;            /* サンプルのフォルダ。NULL ならホームの Recordings */
    const char *device;         /* 録音のデバイス（arecord の -D） */
    const char *midi_port, *input_port;
    const char *link_path;      /* キーの RGB 専用。- で無効 */
    const char *out_device;     /* 再生のデバイス（aplay の -D） */
    double tone;                /* 0 でなければ、マイクの代わりにこの高さの音を録る */
    const char *snapshot;       /* 確認用：画面を BMP に書いて終わる */
    const char *keys;           /* 確認用：写す前に押すキー */
    const char *bounce;         /* 鳴らした音を .wav に書いて終わる */
    int bars;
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
            "usage: %s [--link <tty|COMn|->] [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]\n"
            "          [--config <path>] [--dir <path>] [--device <alsa>] [--out <alsa>] [--tone <hz>] [--midi <port>] [--midi-in <port>]\n"
            "          [--snapshot <bmp>] [--keys <chars>] [--bounce <wav>] [--bars <n>]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.link_path = "/dev/serial0";
    opt.vt_path = "/dev/tty1";
#endif
    opt.zoom = 100;
    opt.bars = 4;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--link") == 0 && v) { opt.link_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--config") == 0 && v) { opt.config_path = v; i++; }
        else if (strcmp(a, "--dir") == 0 && v) { opt.dir = v; i++; }
        else if (strcmp(a, "--device") == 0 && v) { opt.device = v; i++; }
        else if (strcmp(a, "--out") == 0 && v) { opt.out_device = v; i++; }
        else if (strcmp(a, "--midi-in") == 0 && v) { opt.input_port = v; i++; }
        else if (strcmp(a, "--midi") == 0 && v) { opt.midi_port = v; i++; }
        else if (strcmp(a, "--tone") == 0 && v) { opt.tone = atof(v); i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--keys") == 0 && v) { opt.keys = v; i++; }
        else if (strcmp(a, "--bounce") == 0 && v) { opt.bounce = v; i++; }
        else if (strcmp(a, "--bars") == 0 && v) { opt.bars = atoi(v); i++; }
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
    if (opt.bars < 1 || opt.bars > 64) {
        fprintf(stderr, "--bars must be between 1 and 64\n");
        return -1;
    }
    if (opt.tone < 0.0 || opt.tone > 10000.0) {
        fprintf(stderr, "--tone must be between 0 and 10000\n");
        return -1;
    }
    return 0;
}

/* ---- 描画先（skjar-tune と同じやり方。タッチは、格子とボタンに使う） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Loop");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Loop", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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

/* ---- プロジェクトのファイル ---- */

static const char *project_file(void)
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
    snprintf(path, sizeof path, "%s" SEP "loop.conf", settings_dir());
    return path;
}

/* ---- 書き出し ---- */

static engine_t engine;

static int bounce(void)
{
    project_paths_t paths;
    if (project_load(project_file(), &engine, paths)) {
        for (int t = 0; t < ENGINE_TRACKS; t++) {
            if (!paths[t][0])
                continue;
            int frames;
            float *data = sample_load_wav(paths[t], &frames);
            if (data)
                free(engine_set_sample(&engine, t, data, frames));
            else
                fprintf(stderr, "cannot read the sample %s\n", paths[t]);
        }
    } else {
        engine_default_pattern(&engine);
    }
    bool ok = sample_bounce(opt.bounce, &engine, opt.bars);
    engine_free(&engine);
    if (!ok) {
        fprintf(stderr, "cannot write %s\n", opt.bounce);
        return 1;
    }
    fprintf(stderr, "wrote %s (%d bars at %d BPM, %.1f s)\n", opt.bounce, opt.bars, engine.tempo,
            1.0 + opt.bars * 240.0 / engine.tempo);
    return 0;
}

/* ---- 回す ---- */

static uint32_t last_tick;

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    uint32_t dt = now - last_tick;
    last_tick = now;
    loop_view_step(dt);
    static uint32_t last_led;
    if (serial_is_open() && now - last_led >= 32) {
        uint8_t rgb[42][3];
        loop_view_leds(now, rgb);
        link_send_leds_rgb(rgb, now);
        last_led = now;
    }
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;

    engine_init(&engine);
    engine.rack = fx_create();
    if (!engine.rack) {
        fprintf(stderr, "cannot allocate effect buffers\n");
        return 1;
    }
    if (opt.bounce)
        return bounce();

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }

    loop_options_t go = {
        /* 確認用の画面の写しでは、プロジェクトを読み書きしない */
        .project_file = opt.snapshot ? NULL : project_file(),
        .sample_dir = opt.dir ? opt.dir : sample_default_dir(),
        .mic_device = opt.device,
        .mic_tone = opt.tone,
        .midi_in = !opt.snapshot && midi_input_open(opt.input_port),
    };
    if (!opt.snapshot && midi_open(opt.midi_port))
        engine.midi = midi_send;
    loop_view_create(lv_screen_active(), &engine, &go, request_quit);

    int result = 0;
    if (opt.snapshot) {
        /* 音は出さず、エンジンを 1 小節と少し進めてから写す（再生の位置と、鳴ったトラックの光が出る） */
        static int16_t block[2 * 256];
        loop_view_key(' ');
        for (const char *k = opt.keys; k && *k; k++) {
            if (k[0] == '\\' && k[1] == 'n') { loop_view_key(KEYS_ENTER); k++; }
            else if (k[0] == '\\' && k[1] == 't') { loop_view_key(KEYS_TAB); k++; }
            else if (k[0] == '\\' && k[1] == 'e') { loop_view_key(KEYS_ESC); k++; }
            else loop_view_key((unsigned char)*k);
        }
        int frames = (int)(engine_step_frames(&engine) * 6.5);
        for (int done = 0; done < frames; done += 256) {
            engine_render(&engine, block, 256);
            loop_view_step(5);
        }
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else {
        if (!engine.midi && opt.midi_port)
            loop_view_set_status("Cannot open MIDI output");
        if (!go.midi_in && opt.input_port)
            loop_view_set_status("Cannot open MIDI input");
        audio_open(&engine, opt.out_device);
        /* HELLO / ALIVE で入力先が PC に戻らないよう、LED のコマンドだけ送る。 */
        if (opt.link_path && strcmp(opt.link_path, "-") && !serial_open(opt.link_path))
            loop_view_set_status("Key LEDs unavailable");
        last_tick = lv_tick_get();
        lv_timer_create(tick_cb, TICK_MS, NULL);
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (idle > 5)
                idle = 5;
            platform_sleep_ms(idle);
        }
        if (serial_is_open()) {
            link_send_leds((const uint8_t[42]){0});
            serial_close();
        }
        loop_view_save();
        audio_close();
        engine_stop(&engine);
        midi_input_close();
        midi_close();
    }

    engine_free(&engine);
    restore_console();
    return result;
}
