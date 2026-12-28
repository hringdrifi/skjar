/*
 * skjar-neko：部屋でくつろぐドット絵の子猫（キーを押すと鳴く）。コンソールから起動し、画面いっぱいに出す。
 *
 * - 画面を部屋に見立てる（room.c）。子猫（kitten.c）は気ままにくつろぎ、キーを押すと、ときどきしぐさを変えて「ニャー」と鳴く。Enter では、ときどき毛を逆立てて「シャー」と鳴く。
 * - キーボードモードで動く：RP2040 に HELLO / ALIVE を送るので（common/src/link.c）、動いている間、
 *   物理キーは PC に行く（PC で打ちながら、画面の猫が鳴く）。キーの中身は CM0 に届かないので、
 *   RP2040 の `ACT`（何かのキーが押された）と `ACT,ENT`（Enter）で反応する（docs/protocol.md の 1.4）。
 *   画面にタッチキーを出さないので、HELLO / ALIVE に `0` を付け、RP2040 に物理キーだけで打てる
 *   レイヤーにしてもらう（2.6）。
 * - PC がつながっていなければ、キーは CM0 に来る（サイバーデッキモード）。そのときはキーを自分で読む
 *   （common/src/keys_source.c）。Esc で終わる。
 * - 終わるのは、画面の左上の × か、（サイバーデッキモードの）Esc。終わると BYE を送り、キーはコンソールに戻る。
 * - 耳がある：マイク（common/src/mic.c）の音を ears.c が聞き分け、呼ぶと振り向き、手を叩くと「!」と見て、
 *   2 回続けて叩くと寄って来る。大きな音には跳び上がって驚き、逃げる。キーの音と、自分の鳴き声は聞かない。
 *
 * 使い方：skjar-neko [--link <tty|COMn|->] [--rotate 0|90|180|270] [--fb <path>] [--touch <path>]
 *                    [--vt <path>] [--zoom <percent>]
 *                    [--meow-chance <percent>] [--hiss-chance <percent>]
 *                    [--no-ears] [--mic <device>] [--loud-dbfs <dBFS>] [--ears-debug]
 *                    [--snapshot <bmp> [--pose <name>]] [--hour <0-23>] [--seed <n>] [--write-sounds <prefix>]
 *                    [--record <mp4> [--events <txt>]]
 *
 * --link：RP2040 との UART（実機の初期値は /dev/serial0）。`-` なら線を開かず、送る行を標準エラーに出す
 *   （PC で試すときの初期値。標準入力に `OUT,PC` や `ACT,ENT` を打つと、RP2040 から届いたことになる）。
 * --meow-chance：キーを押したときに鳴く確率（%。初期値 8）。外れたときは何もしない（子猫はくつろいだまま）。
 *   鳴いたあと MEOW_QUIET_MS の間は鳴かない。
 * --hiss-chance：Enter で威嚇する確率（%。初期値 30）。外れたときは、ほかのキーと同じ扱い。
 * --no-ears：マイクを開かない（音に反応しない）。
 * --mic：録音のデバイス（arecord の -D。初期値は既定のデバイス。Windows では使わない）。
 * --loud-dbfs：これより大きな音で驚く（dBFS。初期値 −28。マイク ICS-43434 でおよそ 92 dB SPL）。
 * --ears-debug：聞こえている大きさ・床・声らしさを 0.5 秒ごとに、聞き分けた音をそのつど標準エラーに出す（しきい値を合わせるとき）。
 * --snapshot：確認用。画面を BMP に書いて終わる（--pose で子猫の姿：sit meow wink paw walk groom eat sleep hiss
 *   look startle flee。
 *   --hour で時刻の「時」を決めて、昼と夜を見る）。
 * --record：紹介の動画用。台本（RECORD_CUES）どおりに子猫を動かし、画面（1920 × 480）を 1 コマずつ ffmpeg に
 *   渡して動画にする（skjar-type の --record と同じやり方。時計は動画の時刻で進める）。音は入れない。
 *   説明と音を付けてレンダリングにはめ込むのは tools/make_neko_demo.py。
 * --events：--record のとき、起きたことを 1 行ずつ書く（「時刻 ms  種類  [値]」。種類は台本の名前、
 *   key（PC に打った 1 打）、meow（値は鳴き声の番号）、hiss。台本の行は「時刻 ms  cue  名前  値」）。make_neko_demo.py が説明と音を合わせるのに使う。
 * --write-sounds：確認用。鳴き声を <prefix>meow0.wav〜 と <prefix>hiss.wav に書いて終わる。
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#define POPEN(c) _popen((c), "wb")
#define PCLOSE(p) _pclose(p)
#else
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

#include "cat_sound.h"
#include "ears.h"
#include "keys_source.h"
#include "kitten.h"
#include "link.h"
#include "mic.h"
#include "platform.h"
#include "room.h"

#define SCREEN_W 1920
#define SCREEN_H 480

/* キーを押したときに鳴く確率（%）。毎回鳴いて吹き出しが変わるとうるさいので、ときどきにする。
 * 鳴いたあと MEOW_QUIET_MS の間は、当たっても鳴かない */
#define MEOW_CHANCE_DEFAULT 8
#define MEOW_QUIET_MS 4000
/* Enter で威嚇する確率（%）。外れたときは、ほかのキーと同じ扱い */
#define HISS_CHANCE_DEFAULT 30
/* 手を叩く音が、前のからこれより短い間に続いたら「続けて叩いた」 */
#define CLAP_PAIR_MS 900
/* 自分の鳴き声のあと、響きが消えるまで聞かない時間 */
#define OWN_SOUND_TAIL_MS 400

typedef struct {
    const char *link_path;
    int rotate;
    const char *fb_path;
    const char *touch_path;
    const char *vt_path;
    int zoom;
    const char *snapshot;
    const char *pose;
    int meow_chance;            /* キーで鳴く確率（%） */
    int hiss_chance;            /* Enter で威嚇する確率（%） */
    int hour;                   /* 確認用：時刻の「時」を決める（昼と夜）。−1 なら今の時刻 */
    long seed;
    const char *write_sounds;
    const char *record;         /* 紹介の動画用：台本どおりに動かして、画面を動画にして終わる */
    const char *events;         /* --record で起きたことを書くファイル */
    bool no_ears;               /* マイクを開かない */
    const char *mic;            /* 録音のデバイス（NULL なら既定） */
    float loud_dbfs;            /* これより大きな音で驚く */
    bool ears_debug;
} options_t;

static volatile sig_atomic_t quit;
static options_t opt;

static void on_signal(int sig)
{
    (void)sig;
    quit = 1;
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage: %s [--link <tty|COMn|->] [--rotate 0|90|180|270] [--fb <path>] [--touch <path>]\n"
            "          [--vt <path>] [--zoom <percent>]\n"
            "          [--meow-chance <percent>] [--hiss-chance <percent>]\n"
            "          [--no-ears] [--mic <device>] [--loud-dbfs <dBFS>] [--ears-debug]\n"
            "          [--snapshot <bmp> [--pose <name>]] [--hour <0-23>] [--seed <n>] [--write-sounds <prefix>]\n"
            "          [--record <mp4> [--events <txt>]]\n", argv0);
}

static int parse_args(int argc, char **argv)
{
#if defined(SKJAR_UI_FBDEV)
    opt.link_path = "/dev/serial0";
    opt.rotate = 90;            /* skjar-ui と同じ向き */
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
#else
    opt.link_path = "-";
#endif
    opt.zoom = 100;
    opt.seed = -1;
    opt.hour = -1;
    opt.hiss_chance = HISS_CHANCE_DEFAULT;
    opt.meow_chance = MEOW_CHANCE_DEFAULT;
    opt.loud_dbfs = EARS_LOUD_DBFS_DEFAULT;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--link") == 0 && v) { opt.link_path = v; i++; }
        else if (strcmp(a, "--rotate") == 0 && v) { opt.rotate = atoi(v); i++; }
        else if (strcmp(a, "--fb") == 0 && v) { opt.fb_path = v; i++; }
        else if (strcmp(a, "--touch") == 0 && v) { opt.touch_path = v; i++; }
        else if (strcmp(a, "--vt") == 0 && v) { opt.vt_path = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "--zoom") == 0 && v) { opt.zoom = atoi(v); i++; }
        else if (strcmp(a, "--snapshot") == 0 && v) { opt.snapshot = v; i++; }
        else if (strcmp(a, "--pose") == 0 && v) { opt.pose = v; i++; }
        else if (strcmp(a, "--hour") == 0 && v) { opt.hour = atoi(v); i++; }
        else if (strcmp(a, "--hiss-chance") == 0 && v) { opt.hiss_chance = atoi(v); i++; }
        else if (strcmp(a, "--meow-chance") == 0 && v) { opt.meow_chance = atoi(v); i++; }
        else if (strcmp(a, "--seed") == 0 && v) { opt.seed = atol(v); i++; }
        else if (strcmp(a, "--write-sounds") == 0 && v) { opt.write_sounds = v; i++; }
        else if (strcmp(a, "--record") == 0 && v) { opt.record = v; i++; }
        else if (strcmp(a, "--events") == 0 && v) { opt.events = v; i++; }
        else if (strcmp(a, "--no-ears") == 0) { opt.no_ears = true; }
        else if (strcmp(a, "--mic") == 0 && v) { opt.mic = v; i++; }
        else if (strcmp(a, "--loud-dbfs") == 0 && v) { opt.loud_dbfs = (float)atof(v); i++; }
        else if (strcmp(a, "--ears-debug") == 0) { opt.ears_debug = true; }
        else { usage(argv[0]); return -1; }
    }
    if (opt.rotate != 0 && opt.rotate != 90 && opt.rotate != 180 && opt.rotate != 270) {
        fprintf(stderr, "--rotate must be 0, 90, 180 or 270\n");
        return -1;
    }
    if (opt.hiss_chance < 0 || opt.hiss_chance > 100 || opt.meow_chance < 0 || opt.meow_chance > 100) {
        fprintf(stderr, "--meow-chance and --hiss-chance must be between 0 and 100\n");
        return -1;
    }
    if (opt.loud_dbfs < -80.0f || opt.loud_dbfs > 0.0f) {
        fprintf(stderr, "--loud-dbfs must be between -80 and 0\n");
        return -1;
    }
    if (opt.zoom < 25 || opt.zoom > 400) {
        fprintf(stderr, "--zoom must be between 25 and 400\n");
        return -1;
    }
    return 0;
}

/* ---- 描画先（skjar-type と同じやり方） ---- */

#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Neko");
    if (opt.zoom != 100)
        lv_sdl_window_set_zoom(disp, opt.zoom / 100.0f);
    lv_sdl_mouse_create();
    return 0;
}

static void restore_console(void) {}

#elif defined(SKJAR_UI_WINDOWS)

static int create_display(void)
{
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Neko", SCREEN_W, SCREEN_H, opt.zoom, true, true);
    if (!disp)
        return -1;
    lv_windows_acquire_pointer_indev(disp);
    return 0;
}

static void restore_console(void) {}

#else /* fbdev */

static int vt_fd = -1;

/* 仮想端末をグラフィックモードにして、コンソールの文字やカーソルが上に描かれないようにする */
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

/* skjar-ui が出ている間は起動しない（画面と UART を取り合わない）。skjar-ui と同じく、
 * フレームバッファのファイルに flock を掛ける（fd は終わるまで開いたまま） */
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

/* ---- 画面：部屋（room.c）と子猫（kitten.c）を ROOM_SCALE 倍して出す ---- */

static lv_obj_t *room_img;
static lv_draw_buf_t *room_buf;
static lv_obj_t *mode_label;
static uint32_t frame[ROOM_W * ROOM_H];         /* 今のコマ（0x00RRGGBB） */
static uint32_t shown[ROOM_W * ROOM_H];         /* 画面に出ているコマ */
static bool shown_valid;
static uint32_t mode_hide_at;
static uint32_t rng;

/* --record のとき：動画の時刻（ms）、部屋の時計（−1 なら今の時刻）、起きたことを書くファイル */
static bool recording;
static uint32_t record_clock_ms;
static int record_hour = -1, record_min;
static FILE *events;

static uint32_t now_ms(void)
{
    return recording ? record_clock_ms : platform_now_ms();
}

static int room_hour(const struct tm *tm)
{
    return record_hour >= 0 ? record_hour : opt.hour >= 0 ? opt.hour : tm->tm_hour;
}

static bool is_night(int hour)
{
    return hour < 6 || hour >= 18;
}

/* 部屋と子猫を描き、前のコマと違う所だけを画面に写す */
static void render(uint32_t now)
{
    struct tm tm;
    platform_localtime(time(NULL), &tm);
    room_draw(frame, room_hour(&tm), record_hour >= 0 ? record_min : tm.tm_min);
    kitten_draw(frame, now);
    if (kitten_hissing()) {
        /* 威嚇の間、部屋を赤くする */
        for (int i = 0; i < ROOM_W * ROOM_H; i++) {
            uint32_t c = frame[i];
            uint32_t r = ((c >> 16) & 0xFF) + 20, g = ((c >> 8) & 0xFF) * 72 / 100, b = (c & 0xFF) * 72 / 100;
            frame[i] = ((r > 255 ? 255 : r) << 16) | (g << 8) | b;
        }
    }

    int x0 = ROOM_W, y0 = ROOM_H, x1 = -1, y1 = -1;
    for (int y = 0; y < ROOM_H; y++) {
        for (int x = 0; x < ROOM_W; x++) {
            if (shown_valid && frame[y * ROOM_W + x] == shown[y * ROOM_W + x])
                continue;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    }
    if (x1 < 0)
        return;

    uint32_t stride = room_buf->header.stride;
    for (int y = y0; y <= y1; y++) {
        uint32_t *first = (uint32_t *)(room_buf->data + (size_t)(y * ROOM_SCALE) * stride);
        for (int x = x0; x <= x1; x++) {
            uint32_t c = frame[y * ROOM_W + x] | 0xFF000000u;
            for (int i = 0; i < ROOM_SCALE; i++)
                first[x * ROOM_SCALE + i] = c;
        }
        for (int i = 1; i < ROOM_SCALE; i++)
            memcpy((uint8_t *)first + (size_t)i * stride + (size_t)x0 * ROOM_SCALE * 4, first + x0 * ROOM_SCALE,
                   (size_t)(x1 - x0 + 1) * ROOM_SCALE * 4);
    }
    memcpy(shown, frame, sizeof shown);
    shown_valid = true;

    lv_area_t area = { x0 * ROOM_SCALE, y0 * ROOM_SCALE, (x1 + 1) * ROOM_SCALE - 1, (y1 + 1) * ROOM_SCALE - 1 };
    lv_obj_invalidate_area(room_img, &area);
}

static void meow(void)
{
    kitten_meow(now_ms());
    rng = rng * 1664525u + 1013904223u;
    int variant = (int)((rng >> 12) % CAT_MEOW_COUNT);
    cat_sound_meow(variant);
    /* スピーカーの鳴き声をマイクが拾うので、鳴いている間は聞かない */
    char kind[8];
    snprintf(kind, sizeof kind, "meow%d", variant);
    ears_deaf(now_ms(), cat_sound_ms(kind) + OWN_SOUND_TAIL_MS);
    if (events)
        fprintf(events, "%u meow %d\n", (unsigned)now_ms(), variant);
}

static void hiss(void)
{
    kitten_hiss(now_ms());
    cat_sound_hiss();
    ears_deaf(now_ms(), cat_sound_ms("hiss") + OWN_SOUND_TAIL_MS);
    if (events)
        fprintf(events, "%u hiss\n", (unsigned)now_ms());
}

static bool roll(int percent)
{
    rng = rng * 1664525u + 1013904223u;
    return (int)((rng >> 8) % 100u) < percent;
}

/* キーが押された：ときどき（opt.meow_chance %）鳴く。鳴いたばかりなら鳴かない。
 * 外れたときは何もしない（子猫はくつろいだまま。寝ていれば起こさない） */
static void key_pressed(void)
{
    static uint32_t quiet_until;
    static bool meowed;
    uint32_t now = now_ms();
    ears_key(now);
    if (meowed && (int32_t)(now - quiet_until) < 0)
        return;
    if (!roll(opt.meow_chance))
        return;
    meowed = true;
    quiet_until = now + MEOW_QUIET_MS;
    meow();
}

/* Enter が押された：ときどき（opt.hiss_chance %）威嚇する。それ以外は、ほかのキーと同じ扱い */
static void enter_pressed(void)
{
    ears_key(now_ms());
    if (roll(opt.hiss_chance))
        hiss();
    else
        key_pressed();
}

static void show_mode(void)
{
    const link_state_t *s = link_state();
    const char *text;
    if (!s->connected)
        text = "No link to the keyboard: keys come here (Esc to quit)";
    else if (s->out == LINK_OUT_PC)
        text = "Keyboard mode: typing to the PC";
    else
        text = "No PC: keys come here (Esc to quit)";
    lv_label_set_text(mode_label, text);
    /* しばらく出して消す（部屋のじゃまをしない） */
    lv_obj_set_hidden(mode_label, false);
    mode_hide_at = now_ms() + 6000;
}

/* 子猫を叩くと鳴く。床を叩くと、そこまで歩く */
static void on_room_pressed(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev)
        return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int x = p.x / ROOM_SCALE, y = p.y / ROOM_SCALE;
    if (kitten_hit(x, y))
        meow();
    else
        kitten_walk_to(x, now_ms());
}

static void on_quit_clicked(lv_event_t *e)
{
    (void)e;
    quit = 1;
}

static void create_screen(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    room_buf = lv_draw_buf_create(SCREEN_W, SCREEN_H, LV_COLOR_FORMAT_XRGB8888, 0);
    room_img = lv_image_create(scr);
    lv_image_set_src(room_img, room_buf);
    lv_obj_set_pos(room_img, 0, 0);
    lv_obj_set_clickable(room_img, true);
    lv_obj_add_event_cb(room_img, on_room_pressed, LV_EVENT_PRESSED, NULL);

    mode_label = lv_label_create(scr);
    lv_obj_set_style_text_font(mode_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(mode_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_color(mode_label, lv_color_hex(0x2A1E20), 0);
    lv_obj_set_style_bg_opa(mode_label, LV_OPA_70, 0);
    lv_obj_set_style_pad_hor(mode_label, 12, 0);
    lv_obj_set_style_pad_ver(mode_label, 6, 0);
    lv_obj_set_style_radius(mode_label, 6, 0);
    lv_obj_align(mode_label, LV_ALIGN_TOP_LEFT, 82, 23);     /* 左上の × の右どなり */
    lv_obj_set_hidden(mode_label, true);

    lv_obj_t *quit_btn = lv_button_create(scr);
    lv_obj_set_size(quit_btn, 60, 60);
    lv_obj_align(quit_btn, LV_ALIGN_TOP_LEFT, 10, 10);
    lv_obj_set_style_radius(quit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(quit_btn, lv_color_hex(0x2A1E20), 0);
    lv_obj_set_style_bg_opa(quit_btn, LV_OPA_50, 0);
    lv_obj_set_style_shadow_width(quit_btn, 0, 0);
    lv_obj_add_event_cb(quit_btn, on_quit_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *x = lv_label_create(quit_btn);
    lv_obj_set_style_text_font(x, &lv_font_montserrat_20, 0);
    lv_label_set_text(x, LV_SYMBOL_CLOSE);
    lv_obj_center(x);

    kitten_init(rng, now_ms());
    render(now_ms());
}

/* ---- キー ---- */

/* RP2040 から：キーボードモードで、PC に打ったキー */
static bool act_seen, enter_seen;

static void on_activity(void *user)
{
    (void)user;
    act_seen = true;
}

static void on_enter(void *user)
{
    (void)user;
    enter_seen = true;
}

static void on_link_changed(const link_state_t *s, void *user)
{
    (void)s;
    (void)user;
    if (mode_label)
        show_mode();
}

static void on_link_shutdown(void *user)
{
    (void)user;
    quit = 1;
}

/* 自分で読んだキー（サイバーデッキモードと、PC の窓） */
static void on_key(uint32_t key)
{
    if (key == KEYS_ESC)
        quit = 1;
    else if (key == KEYS_ENTER)
        enter_pressed();
    else
        key_pressed();
}

static bool link_ok;
static void step(void);

/* ---- 耳：マイクの音を聞き分けて、子猫を反応させる ---- */

static bool ears_on;

static void hear(void)
{
    if (!ears_on)
        return;
    static int16_t buf[4800];
    static uint32_t last_clap, debug_at;
    static bool clapped;
    uint32_t now = now_ms();
    for (int i = 0; i < 8; i++) {
        int n = mic_read(buf, (int)(sizeof buf / sizeof buf[0]), 0);
        if (n < 0) {
            fprintf(stderr, "neko: the microphone stopped, not listening any more\n");
            mic_close();
            ears_on = false;
            return;
        }
        if (n == 0)
            break;
        ears_event_t ev = ears_feed(buf, n, now);
        if (ev == EARS_NONE)
            continue;
        if (opt.ears_debug)
            fprintf(stderr, "ears: %s\n", ears_event_name(ev));
        if (ev == EARS_LOUD) {
            kitten_startle(now);
        } else if (ev == EARS_CLAP) {
            bool pair = clapped && now - last_clap < CLAP_PAIR_MS;
            kitten_hear_clap(pair ? 2 : 1, now);
            /* 3 回目は、また 1 回目から数える */
            clapped = !pair;
            last_clap = now;
        } else {
            kitten_hear_call(now);
        }
    }
    if (opt.ears_debug && (int32_t)(now - debug_at) >= 0) {
        float level, floor_db, voicing;
        ears_levels(&level, &floor_db, &voicing);
        fprintf(stderr, "ears: level %6.1f dBFS  floor %6.1f  voice %.2f\n", level, floor_db, voicing);
        debug_at = now + 500;
    }
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (link_ok)
        link_poll(platform_now_ms());
    /* ACT はキーボードモードのときだけ見る（サイバーデッキモードでは、同じキーを keys_source が読む） */
    if (link_state()->out == LINK_OUT_PC) {
        if (enter_seen)
            enter_pressed();
        else if (act_seen)
            key_pressed();
    }
    act_seen = enter_seen = false;
    keys_source_poll();
    hear();
    step();
}

/* 子猫を動かして描き、モードの表示を消す時刻なら消す */
static void step(void)
{
    uint32_t now = now_ms();
    struct tm tm;
    platform_localtime(time(NULL), &tm);
    kitten_tick(now, is_night(room_hour(&tm)));
    if (kitten_reply_due(now))
        meow();     /* 呼ばれて、鳴いて返事をする */
    render(now);
    if (mode_hide_at && (int32_t)(now - mode_hide_at) >= 0) {
        lv_obj_set_hidden(mode_label, true);
        mode_hide_at = 0;
    }
}

/* ---- 確認用 ---- */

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

static int write_sounds(const char *prefix)
{
    char path[600];
    for (int v = 0; v <= CAT_MEOW_COUNT; v++) {
        char kind[8];
        if (v < CAT_MEOW_COUNT)
            snprintf(kind, sizeof kind, "meow%d", v);
        else
            snprintf(kind, sizeof kind, "hiss");
        snprintf(path, sizeof path, "%s%s.wav", prefix, kind);
        if (!cat_sound_write(path, kind)) {
            fprintf(stderr, "cannot write %s\n", path);
            return 1;
        }
        fprintf(stderr, "wrote %s\n", path);
    }
    return 0;
}

/* ---- 紹介の動画用：台本どおりに動かして、画面を動画にする ---- */

#define RECORD_FPS     30
#define RECORD_END_MS  42000

typedef struct {
    uint32_t ms;
    const char *what;   /* kitten_cue の名前か、"type"（PC に打ち始める。arg は打ち終える時刻）、
                         * "meow"（打っている中で鳴く）、"enter"（Enter で威嚇）、"night"（arg 時になる） */
    int arg;
} cue_t;

/* 座って → ごはん → 戻って毛づくろい → PC で打つ（ときどき鳴く）→ Enter でシャー → 夜になって寝る。
 * 鳴くのは、実際は 1 打ごとに 8%（MEOW_CHANCE_DEFAULT）。動画では見せたいところで鳴かせる */
static const cue_t RECORD_CUES[] = {
    {     0, "sit",      0 },
    {  4000, "eat",      0 },
    { 10500, "walk",   120 },
    { 16300, "groom",    0 },
    { 19500, "sit",      0 },
    { 20000, "type", 29300 },
    { 21200, "meow",     0 },
    { 24800, "meow",     0 },
    { 27600, "meow",     0 },
    { 29800, "enter",    0 },
    { 32500, "night",   21 },
    { 34000, "sleep",    0 },
};
#define RECORD_CUE_COUNT ((int)(sizeof RECORD_CUES / sizeof RECORD_CUES[0]))

static int run_record(void)
{
    char cmd[900];
    snprintf(cmd, sizeof cmd,
             "ffmpeg -loglevel error -y -f rawvideo -pix_fmt bgr0 -s %dx%d -r %d -i - "
             "-c:v libx264 -preset slow -crf 14 -pix_fmt yuv420p -movflags +faststart \"%s\"",
             SCREEN_W, SCREEN_H, RECORD_FPS, opt.record);
    if (opt.events && !(events = fopen(opt.events, "w"))) {
        fprintf(stderr, "record: cannot write %s\n", opt.events);
        return 1;
    }
    FILE *pipe = POPEN(cmd);
    if (!pipe) {
        fprintf(stderr, "record: cannot start ffmpeg\n");
        return 1;
    }

    record_hour = 15;
    record_min = 10;
    kitten_set_scripted(true);
    lv_label_set_text(mode_label, "Keyboard mode: typing to the PC");
    lv_obj_set_hidden(mode_label, false);
    mode_hide_at = 6000;

    const uint32_t frames = RECORD_END_MS * RECORD_FPS / 1000u;
    uint32_t key_rng = 20261206u;
    uint32_t next_key_ms = 0, type_until = 0;
    int cue = 0;
    int result = 0;
    for (uint32_t f = 0; f < frames; f++) {
        record_clock_ms = f * 1000u / RECORD_FPS;
        /* 部屋の時計：動画の 1 秒を 1 分にして進める（針が動くのが見える） */
        record_min = (10 + (int)(record_clock_ms / 1000u)) % 60;
        while (cue < RECORD_CUE_COUNT && RECORD_CUES[cue].ms <= record_clock_ms) {
            const cue_t *c = &RECORD_CUES[cue++];
            if (events)
                fprintf(events, "%u cue %s %d\n", (unsigned)c->ms, c->what, c->arg);
            if (strcmp(c->what, "type") == 0) {
                next_key_ms = c->ms;
                type_until = (uint32_t)c->arg;
            } else if (strcmp(c->what, "meow") == 0) {
                meow();
            } else if (strcmp(c->what, "enter") == 0) {
                hiss();
            } else if (strcmp(c->what, "night") == 0) {
                record_hour = c->arg;
                record_min = 0;
            } else {
                kitten_cue(c->what, c->arg, record_clock_ms);
            }
        }
        /* PC に打っている 1 打 1 打（子猫は反応しない。音と画面の説明に使う） */
        while (next_key_ms && next_key_ms <= record_clock_ms && next_key_ms < type_until) {
            if (events)
                fprintf(events, "%u key\n", (unsigned)next_key_ms);
            key_rng = key_rng * 1664525u + 1013904223u;
            next_key_ms += 110 + (key_rng >> 16) % 120;
        }
        step();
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
    if (events) {
        fprintf(events, "%u end\n", (unsigned)RECORD_END_MS);
        fclose(events);
        events = NULL;
    }
    if (PCLOSE(pipe) != 0) {
        fprintf(stderr, "record: ffmpeg failed\n");
        result = 1;
    }
    if (!result)
        fprintf(stderr, "record: wrote %s (%.1f s)\n", opt.record, RECORD_END_MS / 1000.0);
    return result;
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;
    if (opt.write_sounds)
        return write_sounds(opt.write_sounds);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    rng = opt.seed >= 0 ? (uint32_t)opt.seed : (uint32_t)time(NULL) ^ platform_now_ms();

    if (opt.record) {
        recording = true;
        rng = opt.seed >= 0 ? (uint32_t)opt.seed : 20261206u;
    }

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }
    create_screen();

    if (opt.record) {
        lv_tick_set_cb(now_ms);
        int r = run_record();
        restore_console();
        return r;
    }

    if (opt.snapshot) {
        uint32_t now = platform_now_ms();
        if (opt.pose && !kitten_pose(opt.pose, now)) {
            fprintf(stderr, "unknown pose %s\n", opt.pose);
            return 2;
        }
        render(now + 200);
        lv_timer_handler();
        int r = write_snapshot(opt.snapshot);
        restore_console();
        return r;
    }

    cat_sound_init();
    ears_reset(opt.loud_dbfs);
    if (!opt.no_ears) {
        ears_on = mic_open(opt.mic);
        if (!ears_on)
            fprintf(stderr, "neko: no microphone, the kitten will not hear you\n");
    }

    /* キーボードモード：画面にタッチキーはないので、物理キーだけで打てるレイヤーにしてもらう */
    link_set_touch_keys(false);
    const link_callbacks_t cb = {
        .changed = on_link_changed,
        .shutdown = on_link_shutdown,
        .activity = on_activity,
        .enter = on_enter,
    };
    link_ok = link_open(opt.link_path, &cb);
    if (!link_ok)
        fprintf(stderr, "cannot open %s: keys stay on this side (cyberdeck mode)\n", opt.link_path);
    show_mode();

    keys_source_open(lv_display_get_default(), on_key);
    keys_source_enable(true);
    lv_timer_create(poll_cb, 20, NULL);

    while (!quit && lv_display_get_default() != NULL) {
        uint32_t idle = lv_timer_handler();
        if (idle > 10)
            idle = 10;
        platform_sleep_ms(idle);
    }

    if (link_ok) {
        /* キーをすぐコンソールに戻してもらう（届かなくても、ALIVE が 3 秒途切れれば同じ） */
        link_send_bye();
        link_close();
    }
    if (ears_on)
        mic_close();
    cat_sound_cleanup();
    restore_console();
    return 0;
}
