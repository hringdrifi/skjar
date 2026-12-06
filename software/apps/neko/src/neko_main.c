/*
 * skjar-neko：部屋でくつろぐドット絵の子猫（キーを押すと鳴く）。コンソールから起動し、画面いっぱいに出す。
 *
 * - 画面を部屋に見立てる（room.c）。子猫（kitten.c）は気ままにくつろぎ、キーを押すと、ときどきしぐさを変えて「ニャー」と鳴く。Enter では、ときどき毛を逆立てて「シャー」と鳴く。
 * - キーボードモードで動く：RP2040 に HELLO / ALIVE を送るので（common/src/link.c）、動いている間、
 *   物理キーは PC に行く（PC で打ちながら、画面の猫が鳴く）。キーの中身は CM0 に届かないので、
 *   RP2040 の `ACT`（何かのキーが押された）と `ACT,E`（Enter）で反応する（docs/protocol.md の 1.4）。
 *   画面にタッチキーを出さないので、HELLO / ALIVE に `0` を付け、RP2040 に物理キーだけで打てる
 *   レイヤーにしてもらう（2.6）。
 * - PC がつながっていなければ、キーは CM0 に来る（サイバーデッキモード）。そのときはキーを自分で読む
 *   （common/src/keys_source.c）。Esc で終わる。
 * - 終わるのは、画面の右上の × か、（サイバーデッキモードの）Esc。終わると BYE を送り、キーはコンソールに戻る。
 *
 * 使い方：skjar-neko [--link <tty|COMn|->] [--rotate 0|90|180|270] [--fb <path>] [--touch <path>]
 *                    [--vt <path>] [--zoom <percent>]
 *                    [--meow-chance <percent>] [--hiss-chance <percent>]
 *                    [--snapshot <bmp> [--pose <name>]] [--hour <0-23>] [--seed <n>] [--write-sounds <prefix>]
 *
 * --link：RP2040 との UART（実機の初期値は /dev/serial0）。`-` なら線を開かず、送る行を標準エラーに出す
 *   （PC で試すときの初期値。標準入力に `OUT,PC` や `ACT,E` を打つと、RP2040 から届いたことになる）。
 * --meow-chance：キーを押したときに鳴く確率（%。初期値 8）。外れたときは何もしない（子猫はくつろいだまま）。
 *   鳴いたあと MEOW_QUIET_MS の間は鳴かない。
 * --hiss-chance：Enter で威嚇する確率（%。初期値 30）。外れたときは、ほかのキーと同じ扱い。
 * --snapshot：確認用。画面を BMP に書いて終わる（--pose で子猫の姿：sit meow wink paw walk groom eat sleep hiss。
 *   --hour で時刻の「時」を決めて、昼と夜を見る）。
 * --write-sounds：確認用。鳴き声を <prefix>meow0.wav〜 と <prefix>hiss.wav に書いて終わる。
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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
#include "keys_source.h"
#include "kitten.h"
#include "link.h"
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
            "          [--snapshot <bmp> [--pose <name>]] [--hour <0-23>] [--seed <n>] [--write-sounds <prefix>]\n", argv0);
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

static bool is_night(int hour)
{
    return hour < 6 || hour >= 18;
}

/* 部屋と子猫を描き、前のコマと違う所だけを画面に写す */
static void render(uint32_t now)
{
    struct tm tm;
    platform_localtime(time(NULL), &tm);
    room_draw(frame, opt.hour >= 0 ? opt.hour : tm.tm_hour, tm.tm_min);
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
    kitten_meow(platform_now_ms());
    rng = rng * 1664525u + 1013904223u;
    cat_sound_meow((int)((rng >> 12) % CAT_MEOW_COUNT));
}

static void hiss(void)
{
    kitten_hiss(platform_now_ms());
    cat_sound_hiss();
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
    uint32_t now = platform_now_ms();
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
    mode_hide_at = platform_now_ms() + 6000;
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
        kitten_walk_to(x, platform_now_ms());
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
    lv_obj_align(mode_label, LV_ALIGN_TOP_LEFT, 12, 12);
    lv_obj_set_hidden(mode_label, true);

    lv_obj_t *quit_btn = lv_button_create(scr);
    lv_obj_set_size(quit_btn, 60, 60);
    lv_obj_align(quit_btn, LV_ALIGN_TOP_RIGHT, -10, 10);
    lv_obj_set_style_radius(quit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(quit_btn, lv_color_hex(0x2A1E20), 0);
    lv_obj_set_style_bg_opa(quit_btn, LV_OPA_50, 0);
    lv_obj_set_style_shadow_width(quit_btn, 0, 0);
    lv_obj_add_event_cb(quit_btn, on_quit_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *x = lv_label_create(quit_btn);
    lv_obj_set_style_text_font(x, &lv_font_montserrat_20, 0);
    lv_label_set_text(x, LV_SYMBOL_CLOSE);
    lv_obj_center(x);

    kitten_init(rng, platform_now_ms());
    render(platform_now_ms());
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

    uint32_t now = platform_now_ms();
    struct tm tm;
    platform_localtime(time(NULL), &tm);
    kitten_tick(now, is_night(opt.hour >= 0 ? opt.hour : tm.tm_hour));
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

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) != 0)
        return 2;
    if (opt.write_sounds)
        return write_sounds(opt.write_sounds);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    rng = opt.seed >= 0 ? (uint32_t)opt.seed : (uint32_t)time(NULL) ^ platform_now_ms();

    lv_init();
    if (create_display() != 0) {
        fprintf(stderr, "cannot create the display\n");
        return 1;
    }
    create_screen();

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
    cat_sound_cleanup();
    restore_console();
    return 0;
}
