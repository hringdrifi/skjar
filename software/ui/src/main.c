/*
 * SKJÁR のタッチ UI（試作）。
 *
 * 実機（fbdev）：DRM / KMS にページフリップで描き（display_drm.c。ティアリングしない）、使えなければ
 *   /dev/fb0 に描く。タッチは evdev から読む。パネルは 480 × 1920 の縦長なので、LVGL の中で 90° 回して
 *   1920 × 480 の横長として使う。
 * PC（sdl）：Linux / WSL で 1920 × 480 の窓を開き、マウスでタッチの代わりをする。
 * PC（windows）：Windows で同じ窓を開く（Win32）。
 *
 * 使い方：skjar-ui [--link <tty か COMn か ->] [--rotate 0|90|180|270] [--drm <path か off>] [--fb <path>]
 *                  [--touch <path>] [--vt <path>] [--zoom <percent>] [--config <path>] [--background <png>] [--movie <mp4>]
 *                  [--start boot|manual] [--no-poweroff] [--apps <dir>] [--app-user <name か uid>]
 *
 * キーボードモードとサイバーデッキモード：このタッチ UI を出している間がキーボードモード（物理キーは PC へ）。
 * System タブの Console で UI を閉じるとサイバーデッキモード（コンソール。物理キーは CM0 へ）。コンソールで
 * skjar と打つと UI が立ち上がり、キーボードモードに戻る。どちらのモードかは RP2040 に OUT で知らせ、
 * RP2040 はモードごとのキーマップに切り替える。
 *   --start boot   ：電源を入れたとき。PC につながっていなければ、UI を出さずにコンソールへ
 *   --start manual ：コンソールで skjar と打ったとき（初期値）。PC がなければ「PC につないで」を出す
 *
 * Apps タブ：コンソールから起動するアプリ（software/apps/）を、UI から起動する。タイルを叩くと、
 *   1. RP2040 に BYE を送り（物理キーが CM0 に届くようになる）、画面・タッチ・UART を手放す
 *   2. UI のプロセスは残ったまま、アプリを子プロセスで動かして、終わるのを待つ（その間も systemd の
 *      ウォッチドッグに応える。ユニットは動いたままなので、tty1 にログインは出ない）
 *   3. アプリが終わったら、自分自身を exec し直す（--start manual --tab apps。起動時と同じ道で UI が出る。
 *      System タブの Wi-Fi（skjar-wifi）から戻るときは --tab system）
 * 仮想端末はグラフィックモードのままにしておく（アプリは、ログインしていない tty1 を自分では切り替えられない）。
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#else
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(SKJAR_UI_FBDEV)
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#endif

#include "lvgl.h"

#include "applist.h"
#include "deck.h"
#include "backlight.h"
#if defined(SKJAR_UI_FBDEV)
#include "display_drm.h"
#endif
#include "link.h"
#include "music.h"
#include "platform.h"
#include "recorder.h"
#include "settings.h"
#include "ui.h"
#include "../../apps/muse/src/voice.h"

typedef struct {
    const char *link_path;
    int rotate;
    const char *fb_path;
    const char *drm_path;       /* DRM のカード。NULL なら探す。"off" ならフレームバッファに描く */
    const char *touch_path;     /* NULL なら /dev/input を探す */
    const char *vt_path;        /* グラフィックモードにする仮想端末。NULL なら触らない */
    int zoom;                   /* 窓の大きさ（%）。PC の窓だけ */
    const char *config_path;    /* 設定のファイル。NULL なら settings.h の場所 */
    const char *background;     /* 背景の画像（PNG）。NULL なら描いた絵 */
    const char *movie;          /* 隠し機能の動画（mp4 など）。NULL なら設定のフォルダの movie.mp4 */
    const char *font;           /* 日本語のフォント（TTF / OTF / TTC）。NULL なら決まった場所を探す */
    const char *record;         /* 録画の出力（.mp4）。--demo の台本どおりに動かして撮る（recorder.h） */
    const char *demo;           /* 録画の台本 */
    int boot;                   /* --start boot：電源を入れたときの起動 */
    int no_poweroff;
    const char *apps_dir;       /* Apps タブの登録ファイルのフォルダ。NULL なら実行ファイルの近くを探す */
    const char *app_user;       /* Apps タブから起動するアプリのユーザー（名前か uid）。NULL なら UI と同じ */
    const char *muse_bridge;    /* Widget strip の Muse につなぐコマンド。NULL なら、実機では決まった場所を探す */
    int start_in_apps;          /* --tab apps：Apps タブを開いて始める（アプリから戻ったとき） */
    int start_in_system;        /* --tab system：System タブを開いて始める（Wi-Fi から戻ったとき） */
} options_t;

static volatile sig_atomic_t quit;
static volatile sig_atomic_t stop_signal;   /* SIGINT / SIGTERM が届いた（アプリを待っている間なら、アプリも止める） */
static bool to_console;          /* コンソールへ移るために終わる */
static options_t opt;

static void on_signal(int sig)
{
    (void)sig;
    stop_signal = 1;
    quit = 1;
}

static uint32_t now_ms(void)
{
    return platform_now_ms();
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage: %s [--link <tty|COMn|->] [--rotate 0|90|180|270] [--drm <path|off>] [--fb <path>]\n"
            "          [--touch <path>]\n"
            "          [--vt <path>] [--zoom <percent>] [--config <path>] [--background <png>] [--movie <mp4>]\n"
            "          [--font <ttf>] [--start boot|manual] [--no-poweroff]\n"
            "          [--apps <dir>] [--app-user <name|uid>] [--muse-bridge <command>] [--muse-tone <hz>]\n"
            "          [--record <mp4> --demo <script>]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.link_path = "/dev/serial0";
    opt.rotate = 90;            /* TODO（実機）：パネルの向きと付け方で 90 か 270 かを決める */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#else
    opt.link_path = "-";
    opt.rotate = 0;
    opt.no_poweroff = 1;        /* PC で試すときに PC の電源を切らない */
#endif
    opt.zoom = 100;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--link") == 0 && v) { opt.link_path = v; i++; }
        else if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--drm") == 0 && v) { opt.drm_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--config") == 0 && v) { opt.config_path = v; i++; }
        else if (strcmp(a, "--background") == 0 && v) { opt.background = v; i++; }
        else if (strcmp(a, "--movie") == 0 && v) { opt.movie = v; i++; }
        else if (strcmp(a, "--font") == 0 && v) { opt.font = v; i++; }
        else if (strcmp(a, "--record") == 0 && v) { opt.record = v; i++; }
        else if (strcmp(a, "--demo") == 0 && v) { opt.demo = v; i++; }
        else if (strcmp(a, "--start") == 0 && v) { opt.boot = strcmp(v, "boot") == 0; i++; }
        else if (strcmp(a, "--no-poweroff") == 0) { opt.no_poweroff = 1; }
        else if (strcmp(a, "--apps") == 0 && v) { opt.apps_dir = v; i++; }
        else if (strcmp(a, "--app-user") == 0 && v) { opt.app_user = v; i++; }
        else if (strcmp(a, "--muse-bridge") == 0 && v) { opt.muse_bridge = v; i++; }
        else if (strcmp(a, "--muse-tone") == 0 && v) { voice_use_tone(atof(v)); i++; }    /* 確認用：マイクの代わりの音 */
        else if (strcmp(a, "--tab") == 0 && v) {
            opt.start_in_apps = strcmp(v, "apps") == 0;
            opt.start_in_system = strcmp(v, "system") == 0;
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
    return 0;
}

/* ---- 電源を切る ---- */

/* サイバーデッキモードへ：RP2040 に知らせて（物理キーを CM0 へ、サイバーデッキのキーマップへ）、UI を閉じる。
 * UI が終わると、systemd が tty1 のログイン（コンソール）を立ち上げる（skjar-ui@.service） */
static void open_console(void)
{
    fprintf(stderr, "switching to the console (cyberdeck mode)\n");
    /* RP2040 は、UI がいなくなる（BYE か ALIVE の途切れ）と、キーを CM0 に送る（サイバーデッキモード）。
     * BYE は、途切れを待たずにすぐ切り替えてもらうため */
    link_send_bye();
    to_console = true;
    quit = 1;
}

/* ---- Apps タブ：一覧と起動 ---- */

#if defined(_WIN32)
#define DIR_SEP '\\'
#else
#define DIR_SEP '/'
#endif

static app_entry_t apps[APPLIST_MAX];
static int app_count;
static char apps_dir[700];
static app_entry_t launch;       /* 叩かれたアプリ */
/* System タブの Wi-Fi ボタンで動かすアプリ。Apps タブには出さないので登録ファイルはなく、ここで作る。
 * NetworkManager の設定を変えるので root のまま動かす */
static app_entry_t wifi_app = { .name = "Wi-Fi", .exec = "skjar-wifi", .order = 100, .as_root = true };
static const char *launch_tab = "apps";    /* 叩いたときに開いていたタブ。アプリが終わったら、そこに戻る */
static bool launching;           /* アプリを動かすために、メインループを抜ける */

/* 登録ファイルを読む。フォルダは --apps か、次のものを順にすべて読んで 1 つの一覧にする（同じ名前なら先のもの）：
 * インストールしたときの <prefix>/share/skjar/apps（実行ファイルは <prefix>/bin）、ビルドのフォルダの apps、
 * CMake の外で入れるアプリ（Doom の build.sh install）が置く /usr/local/share/skjar/apps。
 * 後から入れたアプリが、UI をどこから動かしていても出るように */
static void load_apps(void)
{
    char bin[512] = "";
    const char *self = platform_exe_path();
    if (self) {
        snprintf(bin, sizeof bin, "%s", self);
        char *sep = strrchr(bin, DIR_SEP);
        if (sep)
            *sep = '\0';
    }
    wifi_app.installed = applist_find(wifi_app.exec, bin, wifi_app.path, sizeof wifi_app.path);
    fprintf(stderr, "apps: Wi-Fi %s\n", wifi_app.installed ? wifi_app.path : "is not installed (skjar-wifi)");
    if (opt.apps_dir) {
        snprintf(apps_dir, sizeof apps_dir, "%s", opt.apps_dir);
        app_count = applist_load(apps_dir, bin, apps, 0, APPLIST_MAX);
        if (app_count < 0) {
            fprintf(stderr, "apps: no folder %s\n", apps_dir);
            app_count = 0;
        }
        fprintf(stderr, "apps: %d in %s\n", app_count, apps_dir);
        return;
    }
    static const char *const places[] = {
        "%s%c..%cshare%cskjar%capps",
        "%s%capps",
#if !defined(_WIN32)
        "/usr/local/share/skjar/apps",
#endif
    };
    app_count = 0;
    apps_dir[0] = '\0';
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++) {
        char dir[sizeof apps_dir];
        snprintf(dir, sizeof dir, places[i], bin, DIR_SEP, DIR_SEP, DIR_SEP, DIR_SEP, DIR_SEP);
        int n = applist_load(dir, bin, apps, app_count, APPLIST_MAX);
        if (n < 0)
            continue;
        fprintf(stderr, "apps: read %s (%d new)\n", dir, n - app_count);
        app_count = n;
        if (!apps_dir[0])
            snprintf(apps_dir, sizeof apps_dir, "%s", dir);   /* 「No apps installed」に出す、最初に見つけたフォルダ */
    }
    int ready = 0;
    for (int i = 0; i < app_count; i++)
        ready += apps[i].installed;
    fprintf(stderr, "apps: %d (%d installed)\n", app_count, ready);
}

/* Apps タブのタイルが叩かれた：RP2040 に知らせて（UI がいなくなるので、物理キーを CM0 へ）、メインループを
 * 抜ける。そのあと main がアプリを動かす */
static void launch_app(const app_entry_t *app)
{
    if (opt.record || launching || !app->installed)
        return;
    fprintf(stderr, "apps: starting %s (%s)\n", app->name, app->path);
    launch = *app;
    launch_tab = ui_tab();
    launching = true;
    link_send_bye();
    quit = 1;
}

static void watchdog_ping(void);

/* アプリが終わって UI を起動し直すときに開くタブ（起動したボタンのあるタブ） */
static const char *return_tab(void)
{
    return launch_tab;
}

#if defined(_WIN32)

/* Windows（PC で試すとき）：アプリの窓が閉じるまで待つ。端末（ログの出る先）は受け継ぐ */
static void quote_arg(char *out, size_t size, const char *arg)
{
    snprintf(out, size, strchr(arg, ' ') ? "\"%s\"" : "%s", arg);
}

static void run_app(const app_entry_t *app)
{
    char cmd[sizeof app->exec];
    char *args[APPLIST_MAX_ARGS];
    char self[600];
    snprintf(cmd, sizeof cmd, "%s", app->exec);
    if (applist_split(cmd, args, APPLIST_MAX_ARGS) == 0)
        return;
    quote_arg(self, sizeof self, app->path);
    args[0] = self;
    intptr_t rc = _spawnv(_P_WAIT, app->path, (const char *const *)args);
    fprintf(stderr, "apps: %s ended (%d)\n", app->name, (int)rc);
}

/* Windows には exec がないので、新しい UI を動かして、それが終わるまで待つ。返すのは、その終了コード */
static int restart_ui(int argc, char **argv)
{
    static char quoted[72][600];
    static char *args[72];
    const char *self = platform_exe_path();
    if (!self)
        self = argv[0];
    int n = 0;
    quote_arg(quoted[n], sizeof quoted[n], self);
    n++;
    for (int i = 1; i < argc && n < 64; i++) {
        if ((strcmp(argv[i], "--start") == 0 || strcmp(argv[i], "--tab") == 0) && i + 1 < argc) {
            i++;
            continue;
        }
        quote_arg(quoted[n], sizeof quoted[n], argv[i]);
        n++;
    }
    const char *const extra[] = { "--start", "manual", "--tab", return_tab() };
    for (int i = 0; i < 4; i++)
        snprintf(quoted[n++], sizeof quoted[0], "%s", extra[i]);
    for (int i = 0; i < n; i++)
        args[i] = quoted[i];
    args[n] = NULL;
    return (int)_spawnv(_P_WAIT, self, (const char *const *)args);
}

#else

/* 子プロセスや、起動し直す UI に、開いたままのファイル（画面、タッチ、UART）を渡さない */
static void close_files(void)
{
    for (int fd = 3; fd < 1024; fd++)
        close(fd);
}

/* --app-user のユーザー（名前か uid）。root で動いていて、アプリが user=root でないときだけ切り替える */
static const struct passwd *find_app_user(const app_entry_t *app, bool *ok)
{
    *ok = true;
    if (!opt.app_user || app->as_root || geteuid() != 0)
        return NULL;
    const struct passwd *pw = getpwnam(opt.app_user);
    if (!pw) {
        char *end;
        unsigned long uid = strtoul(opt.app_user, &end, 10);
        if (*opt.app_user && !*end)
            pw = getpwuid((uid_t)uid);
    }
    *ok = pw != NULL;
    return pw;
}

/* アプリを子プロセスで動かして、終わるまで待つ。待つ間も、systemd のウォッチドッグに応える */
static void run_app(const app_entry_t *app)
{
    char cmd[sizeof app->exec];
    char *args[APPLIST_MAX_ARGS];
    snprintf(cmd, sizeof cmd, "%s", app->exec);
    if (applist_split(cmd, args, APPLIST_MAX_ARGS) == 0)
        return;
    args[0] = (char *)app->path;

    bool ok;
    const struct passwd *pw = find_app_user(app, &ok);
    if (!ok) {
        /* root のまま動かすことはしない（設定や記録が、思っていないユーザーのものになる） */
        fprintf(stderr, "apps: no user \"%s\" (--app-user), not starting %s\n", opt.app_user, app->name);
        return;
    }

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "apps: fork failed: %s\n", strerror(errno));
        return;
    }
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        if (pw) {
            if (initgroups(pw->pw_name, pw->pw_gid) != 0 || setgid(pw->pw_gid) != 0 || setuid(pw->pw_uid) != 0) {
                fprintf(stderr, "apps: cannot switch to %s: %s\n", pw->pw_name, strerror(errno));
                _exit(126);
            }
            setenv("HOME", pw->pw_dir, 1);
            setenv("USER", pw->pw_name, 1);
            setenv("LOGNAME", pw->pw_name, 1);
            if (chdir(pw->pw_dir) != 0 && chdir("/") != 0)
                _exit(126);
        } else if (!getenv("HOME")) {
            /* systemd のサービスには HOME が無い。シェルのスクリプト（skjar-doom）が設定の場所を決められるように */
            const struct passwd *me = getpwuid(getuid());
            if (me)
                setenv("HOME", me->pw_dir, 1);
        }
        /* ウォッチドッグの相手は UI だけ */
        unsetenv("NOTIFY_SOCKET");
        unsetenv("WATCHDOG_USEC");
        unsetenv("WATCHDOG_PID");
        close_files();
        execv(app->path, args);
        fprintf(stderr, "apps: cannot run %s: %s\n", app->path, strerror(errno));
        _exit(127);
    }

    int status = 0;
    bool told = false;
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR))
            break;
        if (stop_signal && !told) {     /* UI を止められた（systemctl stop など）：アプリも止める */
            kill(pid, SIGTERM);
            told = true;
        }
        watchdog_ping();
        platform_sleep_ms(100);
    }
    if (WIFSIGNALED(status))
        fprintf(stderr, "apps: %s was stopped by signal %d\n", app->name, WTERMSIG(status));
    else
        fprintf(stderr, "apps: %s ended (%d)\n", app->name, WEXITSTATUS(status));
}

/* 自分自身を起動し直す（同じプロセスのまま。systemd から見ると、UI は動き続けている）。
 * 起動のしかたは manual にする（boot のままだと、PC がないときにコンソールへ抜けてしまう）。
 * 戻ってくるのは、起動し直せなかったときだけ */
static int restart_ui(int argc, char **argv)
{
    static char *args[72];
    int n = 0;
    args[n++] = argv[0];
    for (int i = 1; i < argc && n < 64; i++) {
        if ((strcmp(argv[i], "--start") == 0 || strcmp(argv[i], "--tab") == 0) && i + 1 < argc) {
            i++;
            continue;
        }
        args[n++] = argv[i];
    }
    args[n++] = "--start";
    args[n++] = "manual";
    args[n++] = "--tab";
    args[n++] = (char *)return_tab();
    args[n] = NULL;
    const char *self = platform_exe_path();
    close_files();
    execv(self ? self : argv[0], args);
    fprintf(stderr, "apps: cannot restart the UI (%s): %s\n", self ? self : argv[0], strerror(errno));
    return 1;
}

#endif

/* --start boot：電源を入れたとき。RP2040 から PC につながっているかが届くのを 3 秒まで待ち、
 * つながっていれば UI のまま（キーボードモード）、そうでなければコンソールへ */
#define BOOT_WAIT_MS 3000

static void boot_check_cb(lv_timer_t *t)
{
    static uint32_t started;
    if (!started)
        started = lv_tick_get();
    const link_state_t *s = link_state();
    if (s->connected && s->pc_connected == 1) {
        lv_timer_delete(t);             /* PC がある：キーボードモードのまま */
        return;
    }
    if ((s->connected && s->pc_connected == 0) || lv_tick_elaps(started) >= BOOT_WAIT_MS) {
        lv_timer_delete(t);
        open_console();
    }
}

static void do_poweroff(void)
{
    if (opt.no_poweroff) {
        fprintf(stderr, "poweroff requested (ignored)\n");
        return;
    }
    fprintf(stderr, "poweroff\n");
    if (system("systemctl poweroff") != 0)
        fprintf(stderr, "systemctl poweroff failed\n");
}

/* ---- RP2040 とのやり取り ---- */

static void link_changed(const link_state_t *s, void *user)
{
    (void)user;
    ui_show_link_state(s);
}

static void link_shutdown(void *user)
{
    (void)user;
    fprintf(stderr, "link: shutdown requested by the RP2040\n");
    do_poweroff();
}

static void link_touch_label(int layer, int index, const char *code, void *user)
{
    (void)user;
    ui_set_touch_label(layer, index, code);
}

static void link_user_key(int id, bool pressed, void *user)
{
    (void)user;
    ui_user_key(id, pressed);
}

static void link_activity(void *user)
{
    (void)user;
    ui_activity();
}

static void link_enter(void *user)
{
    (void)user;
    ui_enter();
}

static void link_other_key(bool modifier, void *user)
{
    (void)user;
    ui_other_key(modifier);
}

static void link_deck(const char *body, void *user)
{
    (void)user;
    deck_receive(body, now_ms());
}

static void link_timer_cb(lv_timer_t *t)
{
    (void)t;
    link_poll(now_ms());
    deck_poll(now_ms());    /* 受信に時間がかかることがあるので、時刻は読み直す */
    ui_keys_done();
}

/* ---- 描画先 ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(now_ms);
    lv_display_t *disp = lv_sdl_window_create(1920, 480);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR UI");
    if (opt.zoom != 100)
        lv_sdl_window_set_zoom(disp, opt.zoom / 100.0f);
    lv_sdl_mouse_create();
    return 0;
}

static void restore_console(void) {}
static void watchdog_ping(void) {}
static void screen_power(bool on) { (void)on; }    /* 窓は、UI が黒い面で覆うだけ */
static void release_display(void) { lv_deinit(); } /* アプリを動かす前に、窓を閉じる */

#elif defined(SKJAR_UI_WINDOWS)

static int create_display(void)
{
    /* 時刻の関数は、LVGL の Windows のドライバが登録する。
     * 画面の拡大率（DPI）には従わず、--zoom の大きさにする */
    lv_display_t *disp = lv_windows_create_display(L"SKJAR UI", 1920, 480, opt.zoom, true, true);
    if (!disp)
        return -1;
    lv_windows_acquire_pointer_indev(disp);
    return 0;
}

static void restore_console(void) {}
static void watchdog_ping(void) {}
static void screen_power(bool on) { (void)on; }    /* 窓は、UI が黒い面で覆うだけ */
/* アプリを動かす前に、窓を閉じる（閉じるボタンと同じ。ドライバが表示を片付ける） */
static void release_display(void)
{
    lv_display_t *disp = lv_display_get_default();
    HWND window = disp ? lv_windows_get_display_window_handle(disp) : NULL;
    if (window)
        SendMessageW(window, WM_CLOSE, 0, 0);
}

#else /* fbdev */

static int vt_fd = -1;

/* 仮想端末をグラフィックモードにして、コンソールの文字やカーソルが UI の上に描かれないようにする */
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

/* systemd のウォッチドッグ（skjar-ui@.service の WatchdogSec）に「生きている」を知らせる。描き直しの
 * ループから 1 秒ごとに呼ぶので、UI が固まると止まり、systemd が UI を止めて起動し直す。
 * libsystemd は使わず、$NOTIFY_SOCKET（unix のデータグラム）に直接書く。systemd の外では何もしない */
static void watchdog_ping(void)
{
    static int fd = -2;
    static struct sockaddr_un addr;
    static socklen_t addr_len;
    static uint32_t last_ms;
    if (fd == -2) {
        fd = -1;
        const char *path = getenv("NOTIFY_SOCKET");
        size_t n = path ? strlen(path) : 0;
        if (n == 0 || n >= sizeof addr.sun_path || (path[0] != '/' && path[0] != '@'))
            return;
        memset(&addr, 0, sizeof addr);
        addr.sun_family = AF_UNIX;
        memcpy(addr.sun_path, path, n);
        if (path[0] == '@')
            addr.sun_path[0] = '\0';    /* 抽象名前空間 */
        addr_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n);
        fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (fd >= 0) {
            static const char ready[] = "READY=1";
            sendto(fd, ready, sizeof ready - 1, 0, (struct sockaddr *)&addr, addr_len);
        }
    }
    if (fd < 0)
        return;
    uint32_t now = now_ms();
    if (now - last_ms < 1000)
        return;
    last_ms = now;
    static const char msg[] = "WATCHDOG=1";
    sendto(fd, msg, sizeof msg - 1, 0, (struct sockaddr *)&addr, addr_len);
}

/* パネルの表示を止める・戻す（無操作で画面を消すとき。ui.c の「画面を消す」）。DRM に描いているときは
 * DPMS で、フレームバッファに描いているときは FBIOBLANK で頼む。どちらも、DRM のドライバがパネルを止め
 * （バックライトも消える）、戻すときに初期化し直す。
 * LCD の電源（LCD_EN）は入れたまま（切ると戻らないことがある。ui.c の「画面を消す」） */
static void screen_power(bool on)
{
    if (display_drm_power(on))
        return;
    int fd = open(opt.fb_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "screen: cannot open %s: %s\n", opt.fb_path, strerror(errno));
        return;
    }
    if (ioctl(fd, FBIOBLANK, on ? FB_BLANK_UNBLANK : FB_BLANK_POWERDOWN) != 0)
        fprintf(stderr, "screen: FBIOBLANK %s failed: %s\n", on ? "unblank" : "powerdown", strerror(errno));
    close(fd);
}

static void touch_found(lv_indev_t *indev, lv_evdev_type_t type, void *user)
{
    (void)user;
    if (type == LV_EVDEV_TYPE_ABS) {
        fprintf(stderr, "touch: found a touch device\n");
        return;
    }
    /* キーボード（HID over I2C の物理キー）やマウスは、UI では使わない */
    lv_indev_delete(indev);
}

/* 同じフレームバッファに UI を 2 つ描かせない。2 つ動くと（たとえば回転ありと --rotate 0）、
 * Look の切り替えなどで描き直したほうが勝ち、画面の向きが戻ったように見える。フレームバッファの
 * ファイルに flock を掛け、掛けられなければ終わる。fd は終わるまで開いたまま（閉じると外れる） */
static int fb_lock_fd = -1;

static bool lock_framebuffer(void)
{
    int fd = open(opt.fb_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return true;    /* 開けないなら、このあと lv_linux_fbdev_set_file が知らせる */
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK) {
            fprintf(stderr, "another skjar-ui is already drawing to %s "
                            "(pgrep -a skjar-ui; systemctl status 'skjar-ui@*'; sudo pkill skjar-ui)\n",
                    opt.fb_path);
            close(fd);
            return false;
        }
        /* ほかの理由で掛けられない（flock が使えないなど）：止めずに、ロックなしで続ける */
        fprintf(stderr, "cannot lock %s (%s), starting anyway\n", opt.fb_path, strerror(errno));
        close(fd);
        return true;
    }
    fb_lock_fd = fd;
    return true;
}

/* アプリを動かす前に、画面を手放す：アプリも同じロックを取りにくるので外す。DRM は main が先に閉じている。
 * 仮想端末はグラフィックモードのまま（戻すと、アプリが描くまでコンソールの文字が出る） */
static void release_display(void)
{
    if (fb_lock_fd >= 0)
        close(fb_lock_fd);
    fb_lock_fd = -1;
}

static int create_display(void)
{
    lv_tick_set_cb(now_ms);
    if (!lock_framebuffer())
        return -1;
    /* まず DRM（ページフリップ）。使えなければフレームバッファ（動く絵がティアリングする） */
    lv_display_t *disp = NULL;
    if (!opt.drm_path || strcmp(opt.drm_path, "off") != 0)
        disp = display_drm_create(opt.drm_path);
    if (!disp) {
        fprintf(stderr, "display: drawing to %s (no page flipping, moving pictures may tear)\n", opt.fb_path);
        disp = lv_linux_fbdev_create();
        if (!disp)
            return -1;
        if (lv_linux_fbdev_set_file(disp, opt.fb_path) != LV_RESULT_OK) {
            fprintf(stderr, "cannot open %s\n", opt.fb_path);
            return -1;
        }
    }
    /* DPI は PC（SDL / Windows）と同じ初期値にする。fbdev のドライバはパネルの物理的な幅から DPI を出し
     * （8.8″ は約 220）、標準のテーマはそれに合わせて余白や角の丸みを大きくするので、ボタンの中身が縮んで
     * PC と見た目が変わる。UI の寸法は 1920 × 480 のピクセルで決めてある。テーマは回転（解像度の変化）の
     * ときに作り直されるので、回す前に決める */
    lv_display_set_dpi(disp, LV_DPI_DEF);
    static const lv_display_rotation_t rot[] = {
        LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90, LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_270,
    };
    lv_display_set_rotation(disp, rot[opt.rotate / 90]);
    fprintf(stderr, "display: %dx%d after rotation\n",
            (int)lv_display_get_horizontal_resolution(disp), (int)lv_display_get_vertical_resolution(disp));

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

/* Widget strip の Muse につなぐプログラム（skjar-muse の橋渡しと同じもの）。アプリと同じユーザーで動かす */
static const char *muse_bridge(void)
{
    if (opt.record || opt.muse_bridge)
        return opt.record ? NULL : opt.muse_bridge;
#if defined(_WIN32)
    return NULL;
#else
    static const char python[] = "/opt/musegadget/venv/bin/python", script[] = "/usr/local/lib/skjar/muse_bridge.py";
    static char command[300];
    if (access(python, X_OK) != 0 || access(script, R_OK) != 0)
        return NULL;
    const app_entry_t as_user = { 0 };
    bool ok;
    const struct passwd *pw = find_app_user(&as_user, &ok);
    if (!ok)
        return NULL;
    char user[100] = "";
    if (pw)
        snprintf(user, sizeof user, "setpriv --reuid=%u --regid=%u --init-groups --no-new-privs ", (unsigned)pw->pw_uid,
                 (unsigned)pw->pw_gid);
    snprintf(command, sizeof command, "exec %s%s -I %s", user, python, script);
    return command;
#endif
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

    backlight_open();

    settings_load(opt.config_path);
    load_apps();

    const link_callbacks_t cb = {
        .changed = link_changed,
        .shutdown = link_shutdown,
        .touch_label = link_touch_label,
        .user_key = link_user_key,
        .activity = link_activity,
        .enter = link_enter,
        .other_key = link_other_key,
        .deck = link_deck,
    };
    if (!link_open(opt.link_path, &cb))
        fprintf(stderr, "running without the RP2040 link\n");
    lv_timer_create(link_timer_cb, 10, NULL);

    /* 隠し機能の動画：渡されなければ、設定のフォルダの movie.mp4 */
    static char movie_path[600];
    if (opt.movie)
        snprintf(movie_path, sizeof movie_path, "%s", opt.movie);
    else
#if defined(_WIN32)
        snprintf(movie_path, sizeof movie_path, "%s\\movie.mp4", settings_dir());
#else
        snprintf(movie_path, sizeof movie_path, "%s/movie.mp4", settings_dir());
#endif

    const ui_actions_t actions = {
        .poweroff = do_poweroff,
        .background_png = opt.background,
        .movie_path = movie_path,
        .font_path = opt.font,
        .open_console = open_console,
        .screen_power = screen_power,
        .apps = apps,
        .app_count = app_count,
        .apps_dir = apps_dir,
        .launch_app = launch_app,
        .muse_bridge = muse_bridge(),
        .start_in_apps = opt.start_in_apps,
        .wifi_app = &wifi_app,
        .start_in_system = opt.start_in_system,
    };
    /* 録画：時計を録画の時計にしてから画面を作る（タイマーや動きが、録画の時計で進むように） */
    if (opt.record && (!opt.demo || !recorder_open(opt.demo, opt.record, 30))) {
        fprintf(stderr, "--record needs a readable --demo script\n");
        return 2;
    }
    ui_create(&actions);
    if (opt.record) {
        int r = recorder_run();
        ui_shutdown();
        music_shutdown();
        link_close();
        return r;
    }

    /* UI が出ている間は、RP2040 がキーを PC に送る（キーボードモード。PC がなければ CM0 へ）。
     * 起動時の HELLO（link_open）と、そのあとの ALIVE で RP2040 が知る */
    if (opt.boot)
        lv_timer_create(boot_check_cb, 100, NULL);

    /* 窓を閉じると表示がなくなる（Windows のドライバ） */
    while (!quit && lv_display_get_default() != NULL) {
        uint32_t idle = lv_timer_handler();
        watchdog_ping();
        if (idle > 10)
            idle = 10;
        platform_sleep_ms(idle);
    }

    ui_shutdown();
    music_shutdown();       /* 鳴らしている音楽（Media タブの SKJAR）を止める。UI を閉じたあとには残さない */
    if (to_console)
        fprintf(stderr, "closed for the console\n");
    /* 画面を消したまま終わらない（次に出るコンソールや UI が見えなくなる） */
    if (lv_display_get_default() != NULL)
        ui_screen_restore();
    link_close();
#if defined(SKJAR_UI_FBDEV)
    display_drm_close();    /* 先に画面をコンソールに返す（そのあとで文字のモードに戻すと、コンソールが描き直す） */
#endif
    /* Apps タブ：アプリを動かして、終わったら UI を起動し直す。止められたとき（SIGTERM）は、起動し直さない */
    if (launching && !stop_signal) {
        release_display();
        run_app(&launch);
        if (!stop_signal) {
            int rc = restart_ui(argc, argv);    /* 実機では、起動し直せなかったときだけ戻る */
            restore_console();
            return rc;
        }
    }
    restore_console();
    return 0;
}
