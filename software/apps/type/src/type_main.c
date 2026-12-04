/*
 * skjar-type：打鍵練習のアプリ。タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール
 * （サイバーデッキモード）から起動し、画面いっぱいに出す。Esc か Quit のボタンで終わり、コンソールに戻る。
 *
 * コンソールでは物理キーが CM0 に届いている（HID over I²C）ので、RP2040 とのやり取り（UART）は使わない。
 * 画面の中身は practice.c、採点は typetest.c、キーは keys_source.c（software/ui/src/ にあり、タッチ UI と
 * 共有する platform.c、settings.c と同じく、当面そこから使う）。
 *
 * 実機（fbdev）：skjar-ui と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（同じ画面に 2 つ描かないよう、フレームバッファのロックを skjar-ui と取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで試す。
 *
 * 使い方：skjar-type [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>]
 *                    [--zoom <percent>] [--config <path>] [--snapshot <bmp> [--finished]]
 *                    [--record <mp4> [--keylog <txt>]]
 *
 * --record：紹介の動画用。決まった打ち方（30 秒の回を 1 つ、間違いと打ち直しを少し）で自分を動かし、
 *   画面（1920 × 480）を 1 コマずつ ffmpeg に渡して動画にする（skjar-ui の recorder.c と同じやり方。
 *   時計は録画の中だけで進めるので、何度撮っても同じ長さになる）。レンダリングにはめ込むのは
 *   tools/make_type_demo.py。
 * --keylog：--record のとき、打ったキーを 1 打 1 行で書く（「時刻 ms  種類  文字」。種類は key・miss・bs、
 *   文字は打つはずだった文字で、空白は space）。3D の動画（tools/make_type_3d.py）で、キーの押し下げと
 *   音を画面に合わせるのに使う。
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
#include "practice.h"
#include "settings.h"

#define SCREEN_W 1920
#define SCREEN_H 480

typedef struct {
    int rotate;
    const char *fb_path;
    const char *touch_path;     /* NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *config_path;    /* 時間と最高の記録のファイル。NULL なら skjar-ui の設定と同じフォルダの type.conf */
    const char *snapshot;       /* 確認用：少し打った画面を BMP に書いて終わる */
    int finished;               /* --snapshot で、時間切れの結果の画面を書く */
    const char *record;         /* 紹介の動画用：決まった打ち方で動かして、画面を動画にして終わる */
    const char *keylog;         /* --record で打ったキーを書くファイル */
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
            "usage: %s [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>]\n"
            "          [--zoom <percent>] [--config <path>] [--snapshot <bmp> [--finished]]\n"
            "          [--record <mp4> [--keylog <txt>]]\n", argv0);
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
        else if (strcmp(a, "--finished") == 0) { opt.finished = 1; }
        else if (strcmp(a, "--record") == 0 && v) { opt.record = v; i++; }
        else if (strcmp(a, "--keylog") == 0 && v) { opt.keylog = v; i++; }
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

/* ---- 描画先（skjar-ui の main.c と同じやり方） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Type");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Type", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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

/* ---- 時間と最高の記録のファイル ---- */

static const char *config_file(void)
{
    static char path[700];
    if (opt.config_path) {
        snprintf(path, sizeof path, "%s", opt.config_path);
        return path;
    }
    /* skjar-ui の設定（ui.conf）と同じフォルダ。なければ作る（1 段上がないときもあるので、2 段まで） */
    settings_load(NULL);
    char parent[600];
    snprintf(parent, sizeof parent, "%s", settings_dir());
    char *last = strrchr(parent, SEP[0]);
    if (last) {
        *last = '\0';
        MKDIR(parent);
    }
    MKDIR(settings_dir());
    snprintf(path, sizeof path, "%s" SEP "type.conf", settings_dir());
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

/* 少し打って（間違いと打ち直しも入れて）、画面を書く */
static int run_snapshot(void)
{
    for (int i = 0; i < 30; i++)
        practice_demo_key("next");
    practice_demo_key("miss");
    practice_demo_key("miss");
    practice_demo_key("next");
    practice_demo_key("miss");
    practice_demo_key("bs");
    for (int i = 0; i < 12; i++)
        practice_demo_key("next");
    if (opt.finished)
        practice_demo_key("finish");
    practice_poll();
    lv_timer_handler();
    return write_snapshot(opt.snapshot);
}

/* ---- 紹介の動画用：決まった打ち方で動かして、画面を動画にする ---- */

#define RECORD_FPS      30
#define RECORD_LEAD_MS  1800    /* 打ち始めるまで */
#define RECORD_RUN_MS   30000   /* 30 秒の回（初期値。行が何度か折り返すところまで見せる） */
#define RECORD_TAIL_MS  4500    /* 結果を見せる時間 */

static uint32_t record_clock_ms;

static uint32_t record_tick(void)
{
    return record_clock_ms;
}

/* 次の 1 打までの間（ms）。約 75 WPM（1 打 160 ms）を中心に、決まった乱数で揺らす。
 * 単語の頭（空白の次）は少し長く */
static uint32_t record_gap(uint32_t *rng, bool word_start)
{
    *rng = *rng * 1664525u + 1013904223u;
    uint32_t jitter = (*rng >> 16) % 110;     /* 0〜109 */
    return 105 + jitter + (word_start ? 70 : 0);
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

    FILE *log = NULL;
    if (opt.keylog && !(log = fopen(opt.keylog, "w"))) {
        fprintf(stderr, "record: cannot write %s\n", opt.keylog);
        PCLOSE(pipe);
        return 1;
    }

    lv_tick_set_cb(record_tick);

    const uint32_t end_ms = RECORD_LEAD_MS + RECORD_RUN_MS + RECORD_TAIL_MS;
    const uint32_t frames = end_ms * RECORD_FPS / 1000u;
    uint32_t rng = 20261204u;
    uint32_t next_key_ms = RECORD_LEAD_MS;
    int typed = 0;
    int fix = 0;                    /* 間違えたあと：1 なら次は Backspace、2 なら打ち直し */
    int result = 0;
    for (uint32_t f = 0; f < frames && !result; f++) {
        record_clock_ms = f * 1000u / RECORD_FPS;
        while (next_key_ms <= record_clock_ms && record_clock_ms < RECORD_LEAD_MS + RECORD_RUN_MS + 200) {
            char next = practice_demo_next_char();
            const char *kind;
            if (fix == 1) {
                kind = "bs";
                fix = 2;
            } else if (typed == 23 || typed == 61 || typed == 131) {
                kind = "miss";                  /* 3 回、間違えてすぐ直す */
                fix = 1;
                typed++;
            } else if (typed == 44 || typed == 100) {
                kind = "miss";                  /* 2 回は、直さずに進む */
                typed++;
            } else {
                kind = "next";
                fix = 0;
                typed++;
            }
            if (log) {
                char ch[2] = {next, 0};
                fprintf(log, "%u %s %s\n", (unsigned)next_key_ms, strcmp(kind, "next") == 0 ? "key" : kind,
                        next == ' ' ? "space" : next ? ch : "-");
            }
            practice_demo_key(kind);
            /* 間違いに気づくまでは少し間が空く */
            next_key_ms += fix == 1 ? 330 : record_gap(&rng, next == ' ');
        }
        practice_poll();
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
    if (log)
        fclose(log);
    if (PCLOSE(pipe) != 0) {
        fprintf(stderr, "record: ffmpeg failed\n");
        result = 1;
    }
    if (!result)
        fprintf(stderr, "record: wrote %s (%.1f s)\n", opt.record, end_ms / 1000.0);
    return result;
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    practice_poll();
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

    /* 確認用の画面の写しと録画では、記録のファイルを読み書きしない */
    practice_create(lv_screen_active(), opt.snapshot || opt.record ? NULL : config_file(), request_quit);

    int result = 0;
    if (opt.snapshot) {
        result = run_snapshot();
    } else if (opt.record) {
        result = run_record();
    } else {
        lv_timer_create(poll_cb, 10, NULL);
        /* 窓を閉じると表示がなくなる（Windows のドライバ） */
        while (!quit && lv_display_get_default() != NULL) {
            uint32_t idle = lv_timer_handler();
            if (idle > 10)
                idle = 10;
            platform_sleep_ms(idle);
        }
    }

    restore_console();
    return result;
}
