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
 *                      [--record <mp4> --audio <wav> [--events <txt>]]
 *
 * --config：プロジェクトのファイル（既定は skjar-ui の設定と同じフォルダの loop.conf）。
 * --dir：サンプルを読む・録った音を置くフォルダ（既定はホームの Recordings）。
 * --device：録音のデバイス（arecord の -D）。--out：再生のデバイス（aplay の -D）。
 * --tone：マイクの代わりに、決まった高さの音を録る（確認用）。
 * --snapshot：確認用。初めのパターンを鳴らしている画面を BMP に書いて終わる（プロジェクトは読まない）。
 * --keys：確認用。--snapshot の前に、この字を順にキーとして押す（"n" は Enter、"e" は Esc を \ の後ろに書く。例 "x\n/"）。
 * --bounce：プロジェクトを --bars 小節（既定 4）鳴らした音を .wav（48 kHz・16 ビット・ステレオ）に書いて終わる
 *   （画面は出さない。音を確かめるのと、曲を書き出すのに使う）。
 * --record：紹介の動画用。決まった台本（初めのパターンを鳴らし、キーでベースを打ち込み、ハットに連打を付け、
 *   LIVE の鍵盤でリードを録り、パターンを複製してランダム化し、
 *   鳴っているミックスを録ってスライスを叩き、ミキサーの LIVE FX のパッドを指で押さえる。約 46 秒）で自分を動かし、画面（1920 × 480、30 fps）を ffmpeg で動画にして、鳴った音を
 *   --audio の .wav（48 kHz・16 ビット・ステレオ）に書いて終わる。時刻は 1 コマずつ進める（実時間ではない）。
 *   プロジェクトは読み書きしない。台本の MIX REC で録った WAV は --dir のフォルダに置く。tools/make_loop_3d.py が使う。
 * --events：--record のとき、台本の記録を 1 行ずつ書く（「時刻 ms  種類  値…」。種類は cue（字幕の区切り）、
 *   char（押したキーの字。16 進）、finger（画面に触れた指 x y、離したら up）、leds（キーの RGB。loop_leds.c の
 *   並びで 42 個の RRGGBB。変わったときだけ）、end）。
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
    const char *record;         /* 紹介の動画用：台本どおりに動かして、画面を動画にして終わる */
    const char *audio;          /* --record で鳴った音を書く .wav */
    const char *events;         /* --record の記録 */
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
            "          [--snapshot <bmp>] [--keys <chars>] [--bounce <wav>] [--bars <n>]\n"
            "          [--record <mp4> --audio <wav> [--events <txt>]]\n", argv0);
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
        else if (strcmp(a, "--record") == 0 && v) { opt.record = v; i++; }
        else if (strcmp(a, "--audio") == 0 && v) { opt.audio = v; i++; }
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
    if (opt.bars < 1 || opt.bars > 64) {
        fprintf(stderr, "--bars must be between 1 and 64\n");
        return -1;
    }
    if (opt.record && !opt.audio) {
        fprintf(stderr, "--record needs --audio <wav>\n");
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
static void render_audio(int16_t *out, int frames) { engine_render(&engine, out, frames); }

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

/* ---- 紹介の動画用：台本どおりに動かして、画面と音を書く ---- */

#define RECORD_FPS      30
#define RECORD_FADE_MS  900     /* 終わりの音を絞る長さ（動画の暗転に合わせる） */

/* 台本の 1 行：kind は c（字幕の区切り。text が名前）、k（キー）、d（指を置く・動かす）、u（指を離す）、e（終わり） */
typedef struct {
    uint32_t ms;
    char kind;
    uint32_t key;
    int x, y;
    const char *text;
} demo_line_t;

/* LIVE FX のパッドの中心（画面の座標。loop_view.c の build_mixer：枠 1522,12、パッド 16,90 + 71 × i、350 × 62） */
#define PAD_X(i)    (1522 + 16 + 175)
#define PAD_Y(i)    (12 + 90 + 71 * (i) + 31)

static const demo_line_t demo_script[] = {
    { 0,     'c', 0, 0, 0, "play" },
    { 600,   'k', ' ', 0, 0, NULL },            /* 初めのパターン（キック、スネア、クラップ、ハット）を鳴らす */
    { 3600,  'c', 0, 0, 0, "steps" },
    { 3850,  'k', 'b', 0, 0, NULL },            /* トラック 5 を SAMPLE から BASS に */
    { 4250,  'k', 'T', 0, 0, NULL },
    { 4750,  'k', 'q', 0, 0, NULL },            /* 1、4、7、9、11、14 番 */
    { 5090,  'k', 'r', 0, 0, NULL },
    { 5460,  'k', 'u', 0, 0, NULL },
    { 5820,  'k', 'a', 0, 0, NULL },
    { 6150,  'k', 'd', 0, 0, NULL },
    { 6530,  'k', 'h', 0, 0, NULL },
    { 7200,  'k', 'N', 0, 0, NULL },            /* 9 番だけ完全 5 度上げる */
    { 7500,  'k', 'a', 0, 0, NULL },
    { 7800,  'k', 'F', 0, 0, NULL },
    { 7920,  'k', 'F', 0, 0, NULL },
    { 8040,  'k', 'F', 0, 0, NULL },
    { 8160,  'k', 'F', 0, 0, NULL },
    { 8280,  'k', 'F', 0, 0, NULL },
    { 8400,  'k', 'F', 0, 0, NULL },
    { 8520,  'k', 'F', 0, 0, NULL },
    { 8900,  'k', 'N', 0, 0, NULL },
    { 9300,  'c', 0, 0, 0, "leds" },            /* キーの光：打ち込んだステップと再生位置 */
    { 12600, 'c', 0, 0, 0, "detail" },
    { 12800, 'k', 'v', 0, 0, NULL },            /* トラック 4（HAT） */
    { 13300, 'k', 'E', 0, 0, NULL },            /* ステップ詳細 */
    { 13700, 'k', 'h', 0, 0, NULL },            /* 14 番 */
    { 14100, 'k', '\n', 0, 0, NULL },           /* VELOCITY → GATE → CHANCE → REPEAT */
    { 14350, 'k', '\n', 0, 0, NULL },
    { 14600, 'k', '\n', 0, 0, NULL },
    { 15000, 'k', '/', 0, 0, NULL },            /* 4 連打 */
    { 15300, 'k', '/', 0, 0, NULL },
    { 15600, 'k', '/', 0, 0, NULL },
    { 16600, 'k', 'E', 0, 0, NULL },
    { 17000, 'c', 0, 0, 0, "live" },
    { 17200, 'k', 'm', 0, 0, NULL },            /* トラック 7 を SAMPLE → BASS → LEAD */
    { 17550, 'k', 'T', 0, 0, NULL },
    { 17850, 'k', 'T', 0, 0, NULL },
    { 18400, 'k', '<', 0, 0, NULL },            /* LIVE の KEYS */
    { 18900, 'k', 'r', 0, 0, NULL },            /* ノート録音 */
    { 19300, 'k', 'a', 0, 0, NULL },            /* C E G A G E C G */
    { 19570, 'k', 'd', 0, 0, NULL },
    { 19840, 'k', 'g', 0, 0, NULL },
    { 20110, 'k', 'h', 0, 0, NULL },
    { 20650, 'k', 'g', 0, 0, NULL },
    { 20920, 'k', 'd', 0, 0, NULL },
    { 21190, 'k', 'a', 0, 0, NULL },
    { 21730, 'k', 'g', 0, 0, NULL },
    { 22500, 'k', 'r', 0, 0, NULL },
    { 23000, 'k', '<', 0, 0, NULL },            /* 録れたノートをメイン画面で見せる */
    { 24200, 'c', 0, 0, 0, "bank" },
    { 24400, 'k', 'G', 0, 0, NULL },            /* BANK を見せる */
    { 25000, 'k', 'W', 0, 0, NULL },            /* A をコピー（BANK は閉じる） */
    { 25400, 'k', 'G', 0, 0, NULL },
    { 25900, 'k', 'w', 0, 0, NULL },            /* B（次の小節の頭から。BANK は閉じる） */
    { 26400, 'k', 'I', 0, 0, NULL },            /* B に貼り付け */
    { 27000, 'k', 'X', 0, 0, NULL },            /* EDIT：LEAD を B の中でランダム化 */
    { 27600, 'k', 'r', 0, 0, NULL },
    { 29000, 'c', 0, 0, 0, "sampler" },
    { 29200, 'k', 'n', 0, 0, NULL },            /* トラック 6（SAMPLE） */
    { 29600, 'k', '\t', 0, 0, NULL },           /* WAVE */
    { 30200, 'k', 'b', 0, 0, NULL },            /* MIX REC：鳴っているミックスを 1 小節ほど録る */
    { 32400, 'k', 'b', 0, 0, NULL },
    { 32900, 'k', ' ', 0, 0, NULL },            /* 止めて、8 つのスライスを鍵盤のように叩く */
    { 33300, 'k', 'q', 0, 0, NULL },
    { 33570, 'k', 'w', 0, 0, NULL },
    { 33840, 'k', 'e', 0, 0, NULL },
    { 34110, 'k', 'r', 0, 0, NULL },
    { 34650, 'k', 'q', 0, 0, NULL },
    { 34920, 'k', 'w', 0, 0, NULL },
    { 35190, 'k', 't', 0, 0, NULL },
    { 35460, 'k', 'i', 0, 0, NULL },
    { 36000, 'k', ' ', 0, 0, NULL },
    { 36400, 'k', '\t', 0, 0, NULL },
    { 37000, 'c', 0, 0, 0, "fx" },
    { 37200, 'k', '>', 0, 0, NULL },            /* ミキサー */
    { 37900, 'd', 0, PAD_X(0), PAD_Y(0), NULL },    /* LOW PASS を押さえる */
    { 39600, 'u', 0, 0, 0, NULL },
    { 40000, 'd', 0, PAD_X(3), PAD_Y(3), NULL },    /* DELAY */
    { 41600, 'u', 0, 0, 0, NULL },
    { 42000, 'c', 0, 0, 0, "end" },
    { 42200, 'k', '>', 0, 0, NULL },            /* メイン画面に戻る */
    { 45600, 'e', 0, 0, 0, NULL },
};

static uint32_t record_clock_ms;
static lv_indev_state_t record_touch = LV_INDEV_STATE_RELEASED;
static lv_point_t record_point;

static uint32_t record_tick(void)
{
    return record_clock_ms;
}

static void record_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = record_point;
    data->state = record_touch;
}

static void wav_header(FILE *f, uint32_t frames)
{
    unsigned char h[44] = { 'R', 'I', 'F', 'F' };
    put_le(h + 4, 36 + frames * 4, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);
    put_le(h + 20, 1, 2);
    put_le(h + 22, 2, 2);
    put_le(h + 24, ENGINE_RATE, 4);
    put_le(h + 28, ENGINE_RATE * 4, 4);
    put_le(h + 32, 4, 2);
    put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, frames * 4, 4);
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, f);
}

static int run_record(void)
{
    const int n = (int)(sizeof demo_script / sizeof demo_script[0]);
    const uint32_t end_ms = demo_script[n - 1].ms;
    char cmd[900];
    snprintf(cmd, sizeof cmd,
             "ffmpeg -loglevel error -y -f rawvideo -pix_fmt bgr0 -s %dx%d -r %d -i - "
             "-c:v libx264 -preset slow -crf 14 -pix_fmt yuv420p -movflags +faststart \"%s\"",
             SCREEN_W, SCREEN_H, RECORD_FPS, opt.record);
    FILE *wav = fopen(opt.audio, "wb");
    if (!wav) {
        fprintf(stderr, "record: cannot write %s\n", opt.audio);
        return 1;
    }
    wav_header(wav, 0);
    FILE *log = NULL;
    if (opt.events && !(log = fopen(opt.events, "w"))) {
        fprintf(stderr, "record: cannot write %s\n", opt.events);
        fclose(wav);
        return 1;
    }
    FILE *pipe = POPEN(cmd);
    if (!pipe) {
        fprintf(stderr, "record: cannot start ffmpeg\n");
        fclose(wav);
        if (log)
            fclose(log);
        return 1;
    }

    lv_tick_set_cb(record_tick);
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, record_read);

    const uint32_t frames = end_ms * RECORD_FPS / 1000u;
    const uint32_t total = end_ms * (ENGINE_RATE / 1000u);
    static int16_t block[2 * (ENGINE_RATE / RECORD_FPS)];
    static uint8_t last_rgb[42][3];
    uint32_t written = 0;
    int next = 0;
    int result = 0;
    for (uint32_t f = 0; f < frames && !result; f++) {
        record_clock_ms = f * 1000u / RECORD_FPS;
        for (; next < n && demo_script[next].ms <= record_clock_ms; next++) {
            const demo_line_t *d = &demo_script[next];
            if (log) {
                if (d->kind == 'c')
                    fprintf(log, "%u cue %s\n", (unsigned)d->ms, d->text);
                else if (d->kind == 'k')
                    fprintf(log, "%u char %x\n", (unsigned)d->ms, (unsigned)d->key);
                else if (d->kind == 'd')
                    fprintf(log, "%u finger %d %d\n", (unsigned)d->ms, d->x, d->y);
                else if (d->kind == 'u')
                    fprintf(log, "%u finger up\n", (unsigned)d->ms);
            }
            if (d->kind == 'k')
                loop_view_key(d->key);
            else if (d->kind == 'd') {
                record_point.x = d->x;
                record_point.y = d->y;
                record_touch = LV_INDEV_STATE_PRESSED;
            } else if (d->kind == 'u')
                record_touch = LV_INDEV_STATE_RELEASED;
        }
        lv_indev_read(touch);
        lv_timer_handler();

        /* このコマのぶんの音（終わりの RECORD_FADE_MS は、だんだん絞る） */
        int count = ENGINE_RATE / RECORD_FPS;
        engine_render(&engine, block, count);
        for (int i = 0; i < count; i++) {
            uint32_t at = written + (uint32_t)i;
            uint32_t fade = RECORD_FADE_MS * (ENGINE_RATE / 1000u);
            if (at + fade > total) {
                float g = at >= total ? 0.0f : (float)(total - at) / (float)fade;
                block[2 * i] = (int16_t)(block[2 * i] * g);
                block[2 * i + 1] = (int16_t)(block[2 * i + 1] * g);
            }
        }
        fwrite(block, sizeof block[0], 2 * (size_t)count, wav);
        written += (uint32_t)count;
        loop_view_step(1000u / RECORD_FPS);
        lv_timer_handler();

        /* キーの RGB（実機で --link のときに送るのと同じ色）。変わったときだけ書く */
        uint8_t rgb[42][3];
        loop_view_leds(record_clock_ms, rgb);
        if (log && (f == 0 || memcmp(rgb, last_rgb, sizeof rgb) != 0)) {
            fprintf(log, "%u leds ", (unsigned)record_clock_ms);
            for (int k = 0; k < 42; k++)
                fprintf(log, "%02x%02x%02x", rgb[k][0], rgb[k][1], rgb[k][2]);
            fputc('\n', log);
        }
        memcpy(last_rgb, rgb, sizeof rgb);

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
    if (log) {
        fprintf(log, "%u end\n", (unsigned)end_ms);
        fclose(log);
    }
    wav_header(wav, written);
    fclose(wav);
    if (PCLOSE(pipe) != 0) {
        fprintf(stderr, "record: ffmpeg failed\n");
        result = 1;
    }
    if (!result)
        fprintf(stderr, "record: wrote %s and %s (%.1f s)\n", opt.record, opt.audio, end_ms / 1000.0);
    return result;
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
        /* 確認用の画面の写しと紹介の動画では、プロジェクトを読み書きしない */
        .project_file = opt.snapshot || opt.record ? NULL : project_file(),
        .sample_dir = opt.dir ? opt.dir : sample_default_dir(),
        .mic_device = opt.device,
        .mic_tone = opt.tone,
        .midi_in = !opt.snapshot && !opt.record && midi_input_open(opt.input_port),
    };
    if (!opt.snapshot && !opt.record && midi_open(opt.midi_port))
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
    } else if (opt.record) {
        result = run_record();
    } else {
        if (!engine.midi && opt.midi_port)
            loop_view_set_status("Cannot open MIDI output");
        if (!go.midi_in && opt.input_port)
            loop_view_set_status("Cannot open MIDI input");
        audio_open(render_audio, opt.out_device);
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
