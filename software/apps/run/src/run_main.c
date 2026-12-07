/*
 * skjar-run：パフィンが黒い砂浜を走り、岩を跳び越え、カモメの下をくぐる横スクロールのゲーム。
 * タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール（サイバーデッキモード）から起動し、画面いっぱいに出す。
 * Esc か、左上の × のボタン（タッチ）で終わり、コンソール（タッチ UI の Apps タブから起動したときは UI）に戻る。
 *
 * コンソールでは物理キーが CM0 に届いている（HID over I²C）ので、RP2040 とのやり取り（UART）は使わない。
 * 画面は run_view.c、中身（跳ぶ、障害物、当たり）は runner.c、キーは software/common/src/keys_source.c。
 *
 * 実機（fbdev）：skjar-type と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで遊ぶ。
 *
 * 使い方：skjar-run [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                   [--config <path>] [--snapshot <bmp> [--over]] [--record <mp4> [--events <txt>]]
 *
 * --record：紹介の動画用。台本（run_record()）どおりに動かし、画面（1920 × 480）を 1 コマずつ ffmpeg に渡して
 *   動画にする（skjar-type と同じやり方。時計は録画の中だけで進めるので、何度撮っても同じになる）。
 *   キーは、自動の操作（runner_autopilot_decide）が押したことにする。
 * --events：--record のとき、起きたことを 1 行ずつ書く（「時刻 ms  種類  [値]」。種類は cue（台本の区切り）、
 *   key（space か s）、crash、end）。説明付きの動画（tools/make_run_demo.py）で、字幕とキーの音に使う。
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#define SEP "\\"
#define POPEN(c) _popen((c), "wb")
#define PCLOSE(p) _pclose(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir((p), 0755)
#define SEP "/"
#define POPEN(c) popen((c), "w")
#define PCLOSE(p) pclose(p)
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
#include "run_view.h"
#include "keys_source.h"
#include "settings.h"

#define SCREEN_W 1920
#define SCREEN_H 480

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* タッチ（× のボタン用）。NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *config_path;    /* 最高点のファイル。NULL なら skjar-ui の設定と同じフォルダの run.conf */
    const char *snapshot;       /* 確認用：自動で少し走らせた画面を BMP に書いて終わる */
    int over;                   /* --snapshot で、当たって終わった画面を書く */
    const char *record;         /* 紹介の動画用：台本どおりに動かして、画面を動画にして終わる */
    const char *events;         /* --record で起きたことを書くファイル */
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
            "          [--config <path>] [--snapshot <bmp> [--over]] [--record <mp4> [--events <txt>]]\n", argv0);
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
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--over") == 0) { opt.over = 1; }
        else if (strcmp(a, "--record") == 0 && v) { opt.record = v; i++; }
        else if (strcmp(a, "--events") == 0 && v) { opt.events = v; i++; }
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
    lv_sdl_window_set_title(disp, "SKJAR Run");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Run", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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
    snprintf(path, sizeof path, "%s" SEP "run.conf", settings_dir());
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

/* ---- 紹介の動画用：台本どおりに動かして、画面を動画にする ---- */

#define RECORD_FPS          30
#define RECORD_SUB          4       /* 1 コマを 4 つに分けて進め、そのたびに自動の操作に判断させる */
#define RECORD_START_MS     3000    /* タイトルを見せてから Space で始める */
#define RECORD_AUTO_MS      20000   /* 始めてから少なくともこれだけ、自動で避ける */
#define RECORD_GULL_MS      7000    /* 初めのカモメが出てから、これだけは避け続ける */
#define RECORD_GIVE_UP_MS   20000   /* そのあと、これだけ待っても当たらなければ打ち切る */
#define RECORD_AGAIN_MS     3500    /* 当たってから、もう一度 Space を押すまで */
#define RECORD_TAIL_MS      4000    /* もう一度走るところを見せる時間 */

static uint32_t record_clock_ms;

static uint32_t record_tick(void)
{
    return record_clock_ms;
}

static FILE *events_file;

static void record_event(const char *kind, const char *value)
{
    if (events_file)
        fprintf(events_file, "%u %s%s%s\n", (unsigned)record_clock_ms, kind, value ? " " : "", value ? value : "");
}

static void record_press(uint32_t key)
{
    record_event("key", key == 's' ? "s" : "space");
    run_view_press(key);
}

static int run_record(void)
{
    char cmd[900];
    snprintf(cmd, sizeof cmd,
             "ffmpeg -loglevel error -y -f rawvideo -pix_fmt bgr0 -s %dx%d -r %d -i - "
             "-c:v libx264 -preset slow -crf 14 -pix_fmt yuv420p -movflags +faststart \"%s\"",
             SCREEN_W, SCREEN_H, RECORD_FPS, opt.record);
    FILE *pipe = POPEN(cmd);
    if (!pipe) {
        fprintf(stderr, "record: cannot start ffmpeg\n");
        return 1;
    }
    if (opt.events && !(events_file = fopen(opt.events, "w"))) {
        fprintf(stderr, "record: cannot write %s\n", opt.events);
        PCLOSE(pipe);
        return 1;
    }

    enum { S_TITLE, S_AUTO, S_LOOSE, S_OVER, S_AGAIN, S_DONE } stage = S_TITLE;
    uint32_t stage_at = 0;
    bool gull_seen = false;
    uint32_t gull_at = 0;
    int result = 0;
    record_event("cue", "ready");
    for (uint32_t f = 0; stage != S_DONE && !result; f++) {
        uint32_t f0 = f * 1000u / RECORD_FPS, f1 = (f + 1) * 1000u / RECORD_FPS;
        for (int s = 0; s < RECORD_SUB; s++) {
            uint32_t t = f0 + (f1 - f0) * (s + 1) / RECORD_SUB;
            uint32_t dt = t - record_clock_ms;
            record_clock_ms = t;
            const runner_t *g = run_view_game();
            switch (stage) {
            case S_TITLE:
                if (t >= RECORD_START_MS) {
                    record_event("cue", "run");
                    record_press(' ');
                    stage = S_AUTO;
                    stage_at = t;
                }
                break;
            case S_AUTO:
            case S_AGAIN: {
                run_action_t a = runner_autopilot_decide(g);
                if (a == RUN_ACT_JUMP)
                    record_press(' ');
                else if (a == RUN_ACT_DUCK)
                    record_press('s');
                /* カモメが出てから RECORD_GULL_MS は、避け続ける（カモメを見せるため） */
                if (stage == S_AUTO && t - stage_at >= RECORD_AUTO_MS && gull_seen && t - gull_at >= RECORD_GULL_MS) {
                    stage = S_LOOSE;        /* 避けるのをやめて、次の障害物に当たる */
                    stage_at = t;
                } else if (stage == S_AGAIN && t - stage_at >= RECORD_TAIL_MS) {
                    stage = S_DONE;
                }
                break;
            }
            case S_LOOSE:
                if (t - stage_at >= RECORD_GIVE_UP_MS) {
                    fprintf(stderr, "record: never hit anything after the autopilot stopped\n");
                    stage = S_DONE;
                }
                break;
            case S_OVER:
                if (t - stage_at >= RECORD_AGAIN_MS) {
                    record_event("cue", "again");
                    record_press(' ');
                    stage = S_AGAIN;
                    stage_at = t;
                }
                break;
            case S_DONE:
                break;
            }
            run_view_step(dt);
            if (!gull_seen)
                for (int i = 0; i < RUN_MAX_OB; i++)
                    if (g->ob[i].used && g->ob[i].kind >= OB_GULL_LOW && g->ob[i].x < RUN_SCREEN_W - 300) {
                        gull_seen = true;
                        gull_at = t;
                        record_event("cue", "gull");
                        break;
                    }
            if (g->phase == RUN_OVER && (stage == S_AUTO || stage == S_LOOSE || stage == S_AGAIN)) {
                record_event("crash", NULL);
                if (stage == S_AGAIN) {
                    stage = S_DONE;
                } else {
                    record_event("cue", "over");
                    stage = S_OVER;
                    stage_at = t;
                }
            }
        }
        lv_timer_handler();

        lv_draw_buf_t *shot = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_XRGB8888);
        if (!shot) {
            fprintf(stderr, "record: snapshot failed at frame %u\n", (unsigned)f);
            result = 1;
            break;
        }
        for (int y = 0; y < SCREEN_H; y++)
            fwrite(shot->data + (size_t)y * shot->header.stride, 1, SCREEN_W * 4, pipe);
        lv_draw_buf_destroy(shot);
    }
    record_event("end", NULL);
    if (events_file)
        fclose(events_file);
    if (PCLOSE(pipe) != 0) {
        fprintf(stderr, "record: ffmpeg failed\n");
        result = 1;
    }
    if (!result)
        fprintf(stderr, "record: wrote %s (%.1f s)\n", opt.record, record_clock_ms / 1000.0);
    return result;
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    run_view_poll();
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

    /* 録画では、時計を録画の中の時計にする（障害物の並びも毎回同じになる） */
    if (opt.record)
        lv_tick_set_cb(record_tick);
    /* 確認用の画面の写しと録画では、最高点のファイルを読み書きしない */
    run_view_create(lv_screen_active(), opt.snapshot || opt.record ? NULL : config_file(), request_quit);

    int result = 0;
    if (opt.snapshot) {
        run_view_demo(opt.over ? 9000 : 21000, opt.over);
        lv_timer_handler();
        result = write_snapshot(opt.snapshot);
    } else if (opt.record) {
        result = run_record();
    } else {
        /* 60 コマ / 秒くらい */
        lv_timer_create(poll_cb, 16, NULL);
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (idle > 5)
                idle = 5;
            platform_sleep_ms(idle);
        }
    }

    restore_console();
    return result;
}
