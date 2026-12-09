/*
 * Wi-Fi の操作。nmcli を子プロセスで動かし、出力を nmparse.c で読む。
 *
 * 一覧を読み直す手順：
 *   1. nmcli -t -f DEVICE,TYPE,STATE,CONNECTION device              Wi-Fi のデバイスと、つながっている接続
 *   2. nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi list --rescan yes|no
 *      （探し直しを断られたら --rescan no でもう一度。直前に探したばかりだと断られる）
 *   3. nmcli -t -f NAME,TYPE connection show                         保存した接続
 *   4. 保存した Wi-Fi の接続ごとに nmcli -t -g 802-11-wireless.ssid connection show id <名前>
 *      （接続の名前は SSID と違うことがある。cloud-init が作ったものなど）
 *   5. nmcli -t -f IP4.ADDRESS device show <デバイス>
 *
 * つなぐ：保存した接続は nmcli connection up id <名前>（パスワードを渡したら、先に connection modify で書き換える）。
 *   新しい Wi-Fi は nmcli device wifi connect <SSID> [password <パスワード>]。
 *   パスワードは nmcli の引数で渡すので、nmcli が動いている数秒の間は ps から見える（1 人で使う端末なので許す）。
 * 消す：nmcli connection delete id <名前>。
 *
 * シェルを通さず、引数のまま渡す（SSID に空白や記号があってもよい）。出力が英語になるよう LC_ALL=C.UTF-8。
 */
#include "wifi.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

#if !defined(_WIN32)
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#define OUT_MAX         (64 * 1024)
#define PROFILES_MAX    32
#define TIMEOUT_SHORT   15000
#define TIMEOUT_SCAN    25000
#define TIMEOUT_CONNECT 60000
#define CONNECT_WAIT    "45"        /* nmcli -w（秒） */

static bool demo;
static bool demo_instant;           /* テスト：にせものの nmcli を待たずに答えさせる */

/* ---- 子プロセス（nmcli） ---- */

static char out[OUT_MAX];
static size_t out_len;
static bool running;
static uint32_t run_started, run_timeout;
static int run_status;              /* 終わったときの終了コード（−1 なら動かせなかったか、時間切れ） */

static int demo_nmcli(char *const argv[], char *o, size_t size, uint32_t *delay);

#if !defined(_WIN32)
static pid_t child = -1;
static int child_fd = -1;
#endif
static uint32_t demo_ready_at;

static void run_kill(void)
{
#if !defined(_WIN32)
    if (child > 0) {
        kill(child, SIGTERM);
        waitpid(child, NULL, 0);
        child = -1;
    }
    if (child_fd >= 0) {
        close(child_fd);
        child_fd = -1;
    }
#endif
    running = false;
}

static bool run_start(char *const argv[], uint32_t timeout)
{
    out_len = 0;
    out[0] = '\0';
    run_status = -1;
    run_started = platform_now_ms();
    run_timeout = timeout;
    if (demo) {
        uint32_t delay = 300;
        run_status = demo_nmcli(argv, out, sizeof out, &delay);
        out_len = strlen(out);
        demo_ready_at = run_started + (demo_instant ? 0 : delay);
        running = true;
        return true;
    }
#if defined(_WIN32)
    snprintf(out, sizeof out, "Error: nmcli is not available on Windows (use --demo).\n");
    out_len = strlen(out);
    running = true;
    return true;
#else
    int fds[2];
    if (pipe(fds) != 0)
        return false;
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    if (pid == 0) {
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        int null = open("/dev/null", O_RDONLY);
        if (null >= 0) {
            dup2(null, 0);
            close(null);
        }
        setenv("LC_ALL", "C.UTF-8", 1);
        execvp("nmcli", argv);
        fprintf(stderr, "Error: cannot run nmcli: %s\n", strerror(errno));
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    child = pid;
    child_fd = fds[0];
    running = true;
    return true;
#endif
}

/* 終わっていれば true（out と run_status が入っている） */
static bool run_done(void)
{
    if (!running)
        return true;
    uint32_t now = platform_now_ms();
    if (demo) {
        if ((int32_t)(now - demo_ready_at) < 0)
            return false;
        running = false;
        return true;
    }
#if defined(_WIN32)
    running = false;
    return true;
#else
    for (;;) {
        char buf[4096];
        ssize_t r = read(child_fd, buf, sizeof buf);
        if (r > 0) {
            size_t room = sizeof out - 1 - out_len;
            size_t n = (size_t)r < room ? (size_t)r : room;
            memcpy(out + out_len, buf, n);
            out_len += n;
            out[out_len] = '\0';
            continue;
        }
        if (r == 0)
            break;                      /* 書き手が閉じた（nmcli が終わった） */
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (now - run_started > run_timeout) {
                run_kill();
                snprintf(out + out_len, sizeof out - out_len, "\nError: nmcli did not answer in %u s\n",
                         (unsigned)(run_timeout / 1000));
                run_status = -1;
                return true;
            }
            return false;
        }
        break;
    }
    int status = 0;
    waitpid(child, &status, 0);
    child = -1;
    close(child_fd);
    child_fd = -1;
    running = false;
    run_status = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return true;
#endif
}

/* ---- 操作の手順 ---- */

typedef enum { OP_NONE, OP_REFRESH, OP_CONNECT, OP_FORGET } op_t;
typedef enum {
    ST_IDLE,
    ST_DEVICE, ST_LIST, ST_LIST_NORESCAN, ST_PROFILES, ST_PROFILE_SSID, ST_IP,     /* 読み直す */
    ST_MODIFY, ST_UP, ST_DEV_CONNECT,                                               /* つなぐ */
    ST_DELETE,                                                                      /* 消す */
    ST_CLEANUP,                                                                     /* つなげなかった接続を消す */
} step_t;

static wifi_state_t state;          /* 画面に出している状態 */
static wifi_state_t next;           /* 読み直している途中 */
static char profiles[PROFILES_MAX][NET_NAME_MAX];
static int nprofiles, profile_i;
static bool want_rescan;

static op_t op;
static step_t step;
static bool op_ok;
static net_t target;                /* つなぐ・消す相手 */
static char password[80];
static bool cleanup_new;            /* 新しい Wi-Fi につなげなかったら、nmcli が作った接続を消す */
static bool cleanup_done;
static char error[256];
static char what[200];

static void secure_clear(char *p, size_t size)
{
    volatile char *v = p;
    for (size_t i = 0; i < size; i++)
        v[i] = 0;
}

static void fail(const char *text)
{
    nmparse_error(text, error, sizeof error);
}

static bool start(step_t s, char *const argv[], uint32_t timeout)
{
    step = s;
    if (!run_start(argv, timeout)) {
        snprintf(error, sizeof error, "Cannot start nmcli");
        return false;
    }
    return true;
}

static void begin_refresh(void)
{
    memset(&next, 0, sizeof next);
    nprofiles = profile_i = 0;
    char *argv[] = { "nmcli", "-t", "-f", "DEVICE,TYPE,STATE,CONNECTION", "device", NULL };
    start(ST_DEVICE, argv, TIMEOUT_SHORT);
}

static void start_list(bool rescan)
{
    char *argv[] = { "nmcli", "-t", "-f", "IN-USE,SSID,SIGNAL,SECURITY", "device", "wifi", "list",
                     "--rescan", rescan ? "yes" : "no", NULL };
    start(rescan ? ST_LIST : ST_LIST_NORESCAN, argv, rescan ? TIMEOUT_SCAN : TIMEOUT_SHORT);
}

static void start_profile_ssid(void)
{
    char *argv[] = { "nmcli", "-t", "-g", "802-11-wireless.ssid", "connection", "show", "id",
                     profiles[profile_i], NULL };
    start(ST_PROFILE_SSID, argv, TIMEOUT_SHORT);
}

static void start_ip(void)
{
    if (!next.has_device || !next.connection[0]) {
        step = ST_IDLE;
        return;
    }
    char *argv[] = { "nmcli", "-t", "-f", "IP4.ADDRESS", "device", "show", next.dev, NULL };
    start(ST_IP, argv, TIMEOUT_SHORT);
}

static void start_connect(void)
{
    if (target.profile[0] && password[0]) {
        char *argv[] = { "nmcli", "connection", "modify", "id", target.profile,
                         "wifi-sec.key-mgmt", "wpa-psk", "wifi-sec.psk", password, NULL };
        start(ST_MODIFY, argv, TIMEOUT_SHORT);
    } else if (target.profile[0]) {
        char *argv[] = { "nmcli", "-w", CONNECT_WAIT, "connection", "up", "id", target.profile, NULL };
        start(ST_UP, argv, TIMEOUT_CONNECT);
    } else {
        char *argv[12];
        int n = 0;
        argv[n++] = "nmcli";
        argv[n++] = "-w";
        argv[n++] = CONNECT_WAIT;
        argv[n++] = "device";
        argv[n++] = "wifi";
        argv[n++] = "connect";
        argv[n++] = target.ssid;
        if (password[0]) {
            argv[n++] = "password";
            argv[n++] = password;
        }
        if (state.dev[0]) {
            argv[n++] = "ifname";
            argv[n++] = state.dev;
        }
        argv[n] = NULL;
        cleanup_new = true;
        start(ST_DEV_CONNECT, argv, TIMEOUT_CONNECT);
    }
}

/* 読み直しが終わった：画面の状態に移して、操作の結果を返す */
static wifi_event_t refresh_finished(void)
{
    state = next;
    if (op == OP_CONNECT && !op_ok && cleanup_new && !cleanup_done) {
        for (int i = 0; i < state.n; i++) {
            if (strcmp(state.nets[i].ssid, target.ssid) == 0 && state.nets[i].profile[0]) {
                cleanup_done = true;
                snprintf(target.profile, sizeof target.profile, "%s", state.nets[i].profile);
                char *argv[] = { "nmcli", "connection", "delete", "id", target.profile, NULL };
                start(ST_CLEANUP, argv, TIMEOUT_SHORT);
                return WIFI_EV_NONE;
            }
        }
    }
    op_t done = op;
    op = OP_NONE;
    step = ST_IDLE;
    what[0] = '\0';
    switch (done) {
    case OP_CONNECT: return op_ok ? WIFI_EV_CONNECTED : WIFI_EV_FAILED;
    case OP_FORGET: return op_ok ? WIFI_EV_FORGOTTEN : WIFI_EV_FAILED;
    case OP_REFRESH: return op_ok ? WIFI_EV_REFRESHED : WIFI_EV_FAILED;
    default: return WIFI_EV_NONE;
    }
}

wifi_event_t wifi_poll(void)
{
    if (op == OP_NONE || !run_done())
        return WIFI_EV_NONE;
    bool ok = run_status == 0;
    switch (step) {
    case ST_DEVICE:
        if (!ok) {
            fail(out);
            op_ok = false;
            return refresh_finished();
        }
        next.has_device = nmparse_wifi_device(out, next.dev, sizeof next.dev, next.connection, sizeof next.connection);
        if (!next.has_device) {
            if (op == OP_REFRESH) {
                snprintf(error, sizeof error, "No Wi-Fi device found");
                op_ok = false;
            }
            return refresh_finished();
        }
        start_list(want_rescan);
        break;
    case ST_LIST:
        if (!ok) {                      /* 探し直しを断られた：いま知っている分を出す */
            start_list(false);
            break;
        }
        /* fall through */
    case ST_LIST_NORESCAN:
        if (ok) {
            next.n = nmparse_wifi_list(out, next.nets, NET_MAX);
        } else if (op == OP_REFRESH) {
            fail(out);
            op_ok = false;
        }
        {
            char *argv[] = { "nmcli", "-t", "-f", "NAME,TYPE", "connection", "show", NULL };
            start(ST_PROFILES, argv, TIMEOUT_SHORT);
        }
        break;
    case ST_PROFILES:
        nprofiles = ok ? nmparse_wifi_profiles(out, profiles, PROFILES_MAX) : 0;
        profile_i = 0;
        if (nprofiles > 0)
            start_profile_ssid();
        else
            start_ip();
        break;
    case ST_PROFILE_SSID:
        if (ok) {
            char ssid[NET_SSID_MAX];
            nmparse_unescape(out, ssid, sizeof ssid);
            nmparse_mark_saved(next.nets, next.n, ssid, profiles[profile_i]);
        }
        if (++profile_i < nprofiles)
            start_profile_ssid();
        else
            start_ip();
        break;
    case ST_IP:
        if (ok)
            nmparse_ip4(out, next.ip, sizeof next.ip);
        step = ST_IDLE;
        break;
    case ST_MODIFY:
        if (!ok) {
            fail(out);
            op_ok = false;
            secure_clear(password, sizeof password);
            begin_refresh();
            break;
        }
        {
            char *argv[] = { "nmcli", "-w", CONNECT_WAIT, "connection", "up", "id", target.profile, NULL };
            start(ST_UP, argv, TIMEOUT_CONNECT);
        }
        break;
    case ST_UP:
    case ST_DEV_CONNECT:
    case ST_DELETE:
        op_ok = ok;
        if (!ok)
            fail(out);
        secure_clear(password, sizeof password);
        want_rescan = false;
        begin_refresh();
        break;
    case ST_CLEANUP:
        begin_refresh();
        break;
    case ST_IDLE:
        break;
    }
    if (step == ST_IDLE)
        return refresh_finished();
    return WIFI_EV_NONE;
}

/* ---- 外から ---- */

void wifi_init(bool use_demo)
{
    demo = use_demo;
}

void wifi_demo_instant(void)
{
    demo_instant = true;
}

void wifi_shutdown(void)
{
    run_kill();
    secure_clear(password, sizeof password);
    op = OP_NONE;
    step = ST_IDLE;
}

bool wifi_busy(void)
{
    return op != OP_NONE;
}

const char *wifi_busy_what(void)
{
    return op != OP_NONE ? what : "";
}

bool wifi_refresh(bool rescan)
{
    if (op != OP_NONE)
        return false;
    op = OP_REFRESH;
    op_ok = true;
    want_rescan = rescan;
    snprintf(what, sizeof what, rescan ? "Scanning" : "Reading");
    begin_refresh();
    return true;
}

bool wifi_connect(const net_t *net, const char *pw)
{
    if (op != OP_NONE)
        return false;
    op = OP_CONNECT;
    op_ok = false;
    target = *net;
    cleanup_new = cleanup_done = false;
    snprintf(password, sizeof password, "%s", pw ? pw : "");
    snprintf(what, sizeof what, "Connecting to %s", net->ssid);
    error[0] = '\0';
    start_connect();
    return true;
}

bool wifi_forget(const net_t *net)
{
    if (op != OP_NONE || !net->profile[0])
        return false;
    op = OP_FORGET;
    op_ok = false;
    target = *net;
    snprintf(what, sizeof what, "Forgetting %s", net->ssid);
    char *argv[] = { "nmcli", "connection", "delete", "id", target.profile, NULL };
    start(ST_DELETE, argv, TIMEOUT_SHORT);
    return true;
}

const wifi_state_t *wifi_state(void)
{
    return &state;
}

const char *wifi_error(void)
{
    return error;
}

/* ---- にせものの nmcli（demo） ---- */

typedef struct {
    const char *ssid;
    const char *security;
    int signal;
    const char *psk;            /* 正しいパスワード（なしなら NULL） */
    char profile[NET_NAME_MAX]; /* 保存した接続の名前 */
    char saved_psk[80];
} demo_net_t;

static demo_net_t demo_nets[] = {
    { "SKJAR-Home", "WPA2", 82, "skjar1234", "SKJAR-Home", "skjar1234" },
    { "aterm-1a2b3c-g", "WPA2", 64, "password", "", "" },
    { "Cafe Free Wi-Fi", "", 58, NULL, "", "" },
    { "Office:5G", "WPA2 WPA3", 41, "office-pass", "netplan-wlan0-Office", "office-pass" },
    { "Neighbor", "WPA2", 22, "secret-pass", "", "" },
};
#define DEMO_N ((int)(sizeof demo_nets / sizeof demo_nets[0]))
static int demo_in_use = 0;

static void esc_append(char *o, size_t size, const char *s)
{
    size_t w = strlen(o);
    for (; *s && w + 2 < size; s++) {
        if (*s == ':' || *s == '\\')
            o[w++] = '\\';
        o[w++] = *s;
    }
    o[w] = '\0';
}

static void append(char *o, size_t size, const char *s)
{
    size_t w = strlen(o);
    snprintf(o + w, size - w, "%s", s);
}

static int find_arg(char *const argv[], const char *word)
{
    for (int i = 0; argv[i]; i++)
        if (strcmp(argv[i], word) == 0)
            return i;
    return -1;
}

static demo_net_t *demo_by_profile(const char *name)
{
    for (int i = 0; i < DEMO_N; i++)
        if (demo_nets[i].profile[0] && strcmp(demo_nets[i].profile, name) == 0)
            return &demo_nets[i];
    return NULL;
}

static int demo_nmcli(char *const argv[], char *o, size_t size, uint32_t *delay)
{
    o[0] = '\0';
    int i;
    if (find_arg(argv, "DEVICE,TYPE,STATE,CONNECTION") > 0) {
        append(o, size, "wlan0:wifi:");
        append(o, size, demo_in_use >= 0 ? "connected:" : "disconnected:");
        if (demo_in_use >= 0)
            esc_append(o, size, demo_nets[demo_in_use].profile);
        append(o, size, "\nlo:loopback:connected (externally):lo\n");
        return 0;
    }
    if ((i = find_arg(argv, "--rescan")) > 0) {
        if (strcmp(argv[i + 1], "yes") == 0)
            *delay = 1500;
        for (int k = 0; k < DEMO_N; k++) {
            char line[64];
            append(o, size, k == demo_in_use ? "*:" : " :");
            esc_append(o, size, demo_nets[k].ssid);
            snprintf(line, sizeof line, ":%d:%s\n", demo_nets[k].signal,
                     demo_nets[k].security[0] ? demo_nets[k].security : "--");
            append(o, size, line);
        }
        return 0;
    }
    if (find_arg(argv, "NAME,TYPE") > 0) {
        for (int k = 0; k < DEMO_N; k++)
            if (demo_nets[k].profile[0]) {
                esc_append(o, size, demo_nets[k].profile);
                append(o, size, ":802-11-wireless\n");
            }
        append(o, size, "lo:loopback\n");
        return 0;
    }
    if (find_arg(argv, "802-11-wireless.ssid") > 0) {
        demo_net_t *d = demo_by_profile(argv[find_arg(argv, "id") + 1]);
        if (!d) {
            append(o, size, "Error: no such connection profile.\n");
            return 10;
        }
        esc_append(o, size, d->ssid);
        append(o, size, "\n");
        return 0;
    }
    if (find_arg(argv, "IP4.ADDRESS") > 0) {
        append(o, size, "IP4.ADDRESS[1]:192.168.10.");
        char n[8];
        snprintf(n, sizeof n, "%d", 20 + demo_in_use);
        append(o, size, n);
        append(o, size, "/24\n");
        return 0;
    }
    if (find_arg(argv, "modify") > 0) {
        demo_net_t *d = demo_by_profile(argv[find_arg(argv, "id") + 1]);
        if (!d) {
            append(o, size, "Error: unknown connection.\n");
            return 10;
        }
        snprintf(d->saved_psk, sizeof d->saved_psk, "%s", argv[find_arg(argv, "wifi-sec.psk") + 1]);
        return 0;
    }
    if (find_arg(argv, "up") > 0) {
        *delay = 1500;
        demo_net_t *d = demo_by_profile(argv[find_arg(argv, "id") + 1]);
        if (!d) {
            append(o, size, "Error: unknown connection.\n");
            return 10;
        }
        if (d->psk && strcmp(d->psk, d->saved_psk) != 0) {
            append(o, size, "Error: Connection activation failed: Secrets were required, but not provided.\n");
            return 4;
        }
        demo_in_use = (int)(d - demo_nets);
        append(o, size, "Connection successfully activated (D-Bus active path: /org/freedesktop/NetworkManager/ActiveConnection/7)\n");
        return 0;
    }
    if ((i = find_arg(argv, "connect")) > 0) {
        *delay = 2000;
        const char *ssid = argv[i + 1];
        int p = find_arg(argv, "password");
        const char *pw = p > 0 ? argv[p + 1] : "";
        for (int k = 0; k < DEMO_N; k++) {
            demo_net_t *d = &demo_nets[k];
            if (strcmp(d->ssid, ssid) != 0)
                continue;
            /* 本物と同じく、つなげなくても接続は作る（wifi.c が消す） */
            if (!d->profile[0])
                snprintf(d->profile, sizeof d->profile, "%s", d->ssid);
            snprintf(d->saved_psk, sizeof d->saved_psk, "%s", pw);
            if (d->psk && strcmp(d->psk, pw) != 0) {
                append(o, size, d->psk && !pw[0]
                       ? "Error: Connection activation failed: Secrets were required, but not provided.\n"
                       : "Error: Connection activation failed: (7) Secrets were required, but not provided.\n");
                return 4;
            }
            demo_in_use = k;
            append(o, size, "Device 'wlan0' successfully activated with 'a1b2c3d4-0000-0000-0000-000000000000'.\n");
            return 0;
        }
        append(o, size, "Error: No network with SSID '");
        append(o, size, ssid);
        append(o, size, "' found.\n");
        return 10;
    }
    if (find_arg(argv, "delete") > 0) {
        demo_net_t *d = demo_by_profile(argv[find_arg(argv, "id") + 1]);
        if (!d) {
            append(o, size, "Error: unknown connection.\n");
            return 10;
        }
        if (demo_in_use == (int)(d - demo_nets))
            demo_in_use = -1;
        d->profile[0] = '\0';
        d->saved_psk[0] = '\0';
        append(o, size, "Connection successfully deleted.\n");
        return 0;
    }
    append(o, size, "Error: demo nmcli does not know this command.\n");
    return 2;
}
