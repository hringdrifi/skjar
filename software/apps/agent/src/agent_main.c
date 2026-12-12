/*
 * skjar-agent：PC で動く Claude Code と Codex を、SKJÁR から使うアプリ（software/apps/agent/）。
 * skjar-type と同じく、タッチ UI（skjar-ui）とは別の実行ファイルで、コンソール（サイバーデッキモード）
 * から起動し、画面いっぱいに出す。ビルドはタッチ UI と一緒（software/CMakeLists.txt が取り込む）。一覧の画面で Esc か Quit のボタンで終わり、コンソールに戻る。
 *
 * エージェントの本体は PC で動く。このアプリは、PC のブリッジ（software/apps/agent/bridge）を SSH で起動し、
 * 標準入出力で行をやり取りして、表示と入力だけを受け持つ（software/apps/agent/protocol.md）。
 * 画面の中身は agent_view.c、行のやり取りは agent_link.c、子プロセスは agent_proc.c。キー（keys_source.c）と
 * 時刻・設定のフォルダ（platform.c、settings.c）は、タッチ UI のソース（software/ui/src）を使う。
 *
 * 実機（fbdev）：skjar-ui と同じく /dev/fb0 に描き、90° 回して 1920 × 480 の横長で使う。skjar-ui が
 *   出ている間は起動しない（フレームバッファのロックを取り合う）。
 * PC（sdl、windows）：1920 × 480 の窓を開き、窓に打ったキーで試す。
 *
 * 使い方：skjar-agent [--bridge <command>] [--font <ttf>] [--config <path>]
 *                     [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]
 *                     [--snapshot <bmp> [--demo <list|chat|approval>]] [--keys <keys>] [--after <ms>]
 *
 * ブリッジを起動するコマンドは、--bridge、環境変数 SKJAR_AGENT_BRIDGE、設定のファイル（agent.conf の
 * `bridge=...`）の順に探す。例：`ssh pc skjar-agent-bridge`。SSH は鍵で入れるようにしておく
 * （パスワードを聞かれると、つながらない）。
 *
 * --snapshot：確認用。画面を BMP に書いて終わる。--demo を付けると、ブリッジにはつながず、決まった行を
 *   読ませた画面を書く。付けなければ、ブリッジにつないで --after の時間（ms。初めは 5000）だけ動かしてから書く。
 * --keys：確認用。つないで 3 秒たってから、キーを 0.4 秒に 1 つずつ打ったことにする。\n は Enter、\t は Tab、
 *   \e は Esc、\u と \d は ↑ ↓、\b は Backspace、\w は何も打たずに 1 つ分待つ。続いた文字はまとめて打つ。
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

#include "agent_link.h"
#include "agent_view.h"
#include "agent_ime.h"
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
    const char *bridge;         /* ブリッジを起動するコマンド */
    const char *font;           /* 日本語のフォント。NULL なら決まった場所を探す */
    const char *config_path;    /* 設定のファイル。NULL なら skjar-ui の設定と同じフォルダの agent.conf */
    const char *snapshot;       /* 確認用：画面を BMP に書いて終わる */
    const char *demo;           /* --snapshot で出す場面。NULL なら、ブリッジにつないで動かす */
    const char *keys;           /* 確認用：打ったことにするキーの並び */
    int after_ms;               /* --snapshot（--demo なし）で、画面を書くまでの時間 */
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
            "usage: %s [--bridge <command>] [--font <ttf>] [--config <path>]\n"
            "          [--rotate 0|90|180|270] [--fb <path>] [--touch <path>] [--vt <path>] [--zoom <percent>]\n"
            "          [--snapshot <bmp> [--demo <list|chat|approval>]] [--keys <keys>] [--after <ms>]\n", argv0);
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
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--bridge") == 0 && v) { opt.bridge = v; i++; }
        else if (strcmp(a, "--font") == 0 && v) { opt.font = v; i++; }
        else if (strcmp(a, "--config") == 0 && v) { opt.config_path = v; i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--demo") == 0 && v) { opt.demo = v; i++; }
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
    lv_sdl_window_set_title(disp, "SKJAR Agent");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Agent", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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

/* ---- 設定のファイル（1 行に 1 つ、`名前=値`。bridge と font） ---- */

static char conf_bridge[1200];
static char conf_font[600];

static void load_config(void)
{
    char path[700];
    settings_load(NULL);
    if (opt.config_path) {
        snprintf(path, sizeof path, "%s", opt.config_path);
    } else {
        snprintf(path, sizeof path, "%s" SEP "agent.conf", settings_dir());
    }
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[1400];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "bridge=", 7) == 0)
            snprintf(conf_bridge, sizeof conf_bridge, "%s", line + 7);
        else if (strncmp(line, "font=", 5) == 0)
            snprintf(conf_font, sizeof conf_font, "%s", line + 5);
    }
    fclose(f);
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

/* ブリッジの代わりに、決まった行を読ませる */
static int run_snapshot(void)
{
    static const char *const list[] = {
        "{\"ev\":\"ready\",\"v\":1,\"agents\":[\"claude\",\"codex\"],\"cwd\":\"C:\\\\Users\\\\me\"}",
        "{\"ev\":\"sessions\",\"agent\":\"claude\",\"items\":["
        "{\"id\":\"s1\",\"title\":\"キーマップのレイヤーを見直す\",\"cwd\":\"C:\\\\Users\\\\me\\\\repos\\\\skjar\",\"updated\":0},"
        "{\"id\":\"s2\",\"title\":\"Fix the UART CRC check\",\"cwd\":\"C:\\\\Users\\\\me\\\\repos\\\\skjar\",\"updated\":0},"
        "{\"id\":\"s3\",\"title\":\"README の翻訳\",\"cwd\":\"C:\\\\Users\\\\me\\\\repos\\\\notes\",\"updated\":0}]}",
        NULL
    };
    static const char *const chat[] = {
        "{\"ev\":\"opened\",\"agent\":\"claude\",\"session\":\"s1\",\"cwd\":\"C:\\\\Users\\\\me\\\\repos\\\\skjar\",\"model\":\"claude-opus-5-5\"}",
        "{\"ev\":\"history\",\"role\":\"user\",\"text\":\"show me git status\"}",
        "{\"ev\":\"history\",\"role\":\"assistant\",\"text\":\"作業ツリーはきれいです。変更はありません。\"}",
        "{\"ev\":\"history_end\"}",
        "{\"ev\":\"turn\",\"state\":\"start\"}",
        "{\"ev\":\"tool\",\"id\":\"t1\",\"state\":\"start\",\"name\":\"Bash\",\"summary\":\"cargo build --release\"}",
        "{\"ev\":\"tool\",\"id\":\"t1\",\"state\":\"end\",\"name\":\"Bash\",\"ok\":true,\"output\":\"Finished\"}",
        "{\"ev\":\"tool\",\"id\":\"t2\",\"state\":\"start\",\"name\":\"Edit\",\"summary\":\"firmware/rp2040/keyboard.toml\"}",
        "{\"ev\":\"text\",\"id\":\"m1\",\"delta\":\"ビルドは通りました。レイヤー 3 の Fn キーを左親指に移します。\\n\"}",
        "{\"ev\":\"text\",\"id\":\"m1\",\"delta\":\"keyboard.toml を書き換えています (streaming text keeps arriving here)\"}",
        NULL
    };
    static const char *const approval[] = {
        "{\"ev\":\"approval\",\"id\":\"a1\",\"title\":\"Claude wants to run a command\",\"tool\":\"Bash\","
        "\"detail\":\"git push origin fw/thumb-fn\\n\\nリモートにブランチを送ります。\",\"can_session\":true}",
        NULL
    };
    const char *const *sets[] = { list, NULL, NULL };
    if (strcmp(opt.demo, "chat") == 0) {
        sets[1] = chat;
    } else if (strcmp(opt.demo, "approval") == 0) {
        sets[1] = chat;
        sets[2] = approval;
    } else if (strcmp(opt.demo, "list") != 0) {
        fprintf(stderr, "--demo must be list, chat or approval\n");
        return 2;
    }
    for (int s = 0; s < 3; s++)
        for (int i = 0; sets[s] && sets[s][i]; i++)
            agent_view_demo_line(sets[s][i]);
    if (strcmp(opt.demo, "list") == 0)
        agent_view_demo_key(KEYS_DOWN);
    else if (strcmp(opt.demo, "chat") == 0)
        for (const char *p = "run the tests too"; *p; p++)
            agent_view_demo_key((uint32_t)*p);
    agent_view_poll();
    lv_timer_handler();
    return write_snapshot(opt.snapshot);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    agent_view_poll();
}

/* --keys：次の 1 つを打ったことにする */
static void keys_cb(lv_timer_t *t)
{
    static const char *next;
    static int lead = 8;        /* 0.4 秒 × 8：ブリッジがつながって一覧が届くまで待つ */
    if (lead > 0) {
        lead--;
        return;
    }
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
        case 'e': key = KEYS_ESC; break;
        case 'u': key = KEYS_UP; break;
        case 'd': key = KEYS_DOWN; break;
        case 'b': key = KEYS_BACKSPACE; break;
        case 'w': return;
        default: key = '\\'; break;
        }
        agent_view_demo_key(key);
        return;
    }
    /* 文字は、次の区切り（\ で始まるもの）までまとめて打つ */
    agent_view_demo_key(key);
    while (*next && *next != '\\')
        agent_view_demo_key((uint32_t)(unsigned char)*next++);
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    const char *bridge = NULL;
    if (!opt.demo) {
        load_config();
        bridge = opt.bridge;
        if (!bridge || !*bridge)
            bridge = getenv("SKJAR_AGENT_BRIDGE");
        if (!bridge || !*bridge)
            bridge = conf_bridge;
        if (!opt.font && conf_font[0])
            opt.font = conf_font;
    }

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }

    agent_view_create(lv_screen_active(), bridge, opt.font, request_quit);

    int result = 0;
    if (opt.snapshot && opt.demo) {
        result = run_snapshot();
    } else {
        lv_timer_create(poll_cb, 10, NULL);
        if (opt.keys)
            lv_timer_create(keys_cb, 400, NULL);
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
    }

    agent_link_stop();
    agent_ime_close();
    keys_source_enable(false);      /* キーボードの独り占めを解く */
    restore_console();
    return result;
}
