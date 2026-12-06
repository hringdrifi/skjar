/*
 * skjar-neko：キーを押すと猫が鳴くファンアプリ。コンソールから起動し、画面いっぱいに出す。
 *
 * - キーを押すたびに猫の顔が変わり、「ニャー」と鳴く。Enter では威嚇の顔になって「シャー」と鳴く。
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
 *                    [--snapshot <bmp> [--hiss] [--seed <n>]] [--write-sounds <prefix>]
 *
 * --link：RP2040 との UART（実機の初期値は /dev/serial0）。`-` なら線を開かず、送る行を標準エラーに出す
 *   （PC で試すときの初期値。標準入力に `OUT,PC` や `ACT,E` を打つと、RP2040 から届いたことになる）。
 * --snapshot：確認用。顔を 1 つ描いた画面を BMP に書いて終わる（--hiss で威嚇の顔、--seed で顔を選ぶ）。
 * --write-sounds：確認用。鳴き声を <prefix>meow0.wav〜 と <prefix>hiss.wav に書いて終わる。
 */
#include <math.h>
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

#include "cat_face.h"
#include "cat_sound.h"
#include "keys_source.h"
#include "link.h"
#include "platform.h"

#define SCREEN_W 1920
#define SCREEN_H 480

#define BG_CALM  0x201C30
#define BG_HISS  0x4A1622

typedef struct {
    const char *link_path;
    int rotate;
    const char *fb_path;
    const char *touch_path;
    const char *vt_path;
    int zoom;
    const char *snapshot;
    int hiss;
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
            "          [--snapshot <bmp> [--hiss] [--seed <n>]] [--write-sounds <prefix>]\n", argv0);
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
        else if (strcmp(a, "--hiss") == 0) { opt.hiss = 1; }
        else if (strcmp(a, "--seed") == 0 && v) { opt.seed = atol(v); i++; }
        else if (strcmp(a, "--write-sounds") == 0 && v) { opt.write_sounds = v; i++; }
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

/* ---- 画面 ---- */

static lv_obj_t *face_img;
static lv_draw_buf_t *face_buf;
static lv_obj_t *speech_label;
static lv_obj_t *count_label;
static lv_obj_t *mode_label;
static cat_face_t face;
static uint32_t rng;
static int meows, hisses;

static const char *const MEOW_WORDS[] = { "Nya!", "Nyaa~", "Mew!", "Nyan?", "Meow!", "Mrrp!" };
#define MEOW_WORD_COUNT ((int)(sizeof MEOW_WORDS / sizeof MEOW_WORDS[0]))

static void show_face(void)
{
    cat_face_draw(&face, face_buf->data, (int)face_buf->header.stride);

    lv_obj_invalidate(face_img);
}

static void update_count(void)
{
    lv_label_set_text_fmt(count_label, "Nya  %d\nShaa  %d", meows, hisses);
}

static void anim_scale(void *obj, int32_t v)
{
    lv_obj_set_style_transform_scale(obj, v, 0);
}

/* 揺れ：v は進み（0〜1000）。だんだん小さくなる */
static void anim_shake(void *obj, int32_t v)
{
    float t = v / 1000.0f;
    float dx = 18.0f * (1.0f - t) * sinf(t * 3.14159265f * 9.0f);
    lv_obj_set_style_translate_x(obj, (int32_t)dx, 0);
}

static void pop(bool hiss)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, face_img);
    lv_anim_set_exec_cb(&a, anim_scale);
    lv_anim_set_values(&a, hiss ? 300 : 285, 256);
    lv_anim_set_duration(&a, hiss ? 260 : 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    if (hiss) {
        lv_anim_t s;
        lv_anim_init(&s);
        lv_anim_set_var(&s, face_img);
        lv_anim_set_exec_cb(&s, anim_shake);
        lv_anim_set_values(&s, 0, 1000);
        lv_anim_set_duration(&s, 420);
        lv_anim_start(&s);
    }
}

static void meow(void)
{
    cat_face_t next;
    cat_face_random(&next, &face, &rng);
    face = next;
    show_face();
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(BG_CALM), 0);
    lv_label_set_text(speech_label, MEOW_WORDS[(rng >> 4) % MEOW_WORD_COUNT]);
    lv_obj_set_style_text_color(speech_label, lv_color_hex(0xFFE7B0), 0);
    meows++;
    update_count();
    pop(false);
    cat_sound_meow((int)((rng >> 12) % CAT_MEOW_COUNT));
}

static void hiss(void)
{
    cat_face_t angry;
    cat_face_hiss(&angry, &face, &rng);
    face = angry;
    show_face();
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(BG_HISS), 0);
    lv_label_set_text(speech_label, "SHAAA!!");
    lv_obj_set_style_text_color(speech_label, lv_color_hex(0xFF6B6B), 0);
    hisses++;
    update_count();
    pop(true);
    cat_sound_hiss();
}

static void show_mode(void)
{
    const link_state_t *s = link_state();
    const char *text;
    if (!s->connected)
        text = "No link to the keyboard: keys come here";
    else if (s->out == LINK_OUT_PC)
        text = "Keyboard mode: typing to the PC";
    else
        text = "No PC: keys come here (Esc to quit)";
    lv_label_set_text(mode_label, text);
}

static void on_face_clicked(lv_event_t *e)
{
    (void)e;
    meow();
}

static void on_quit_clicked(lv_event_t *e)
{
    (void)e;
    quit = 1;
}

static void create_screen(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(BG_CALM), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    face_buf = lv_draw_buf_create(CAT_FACE_SIZE, CAT_FACE_SIZE, LV_COLOR_FORMAT_ARGB8888, 0);
    face_img = lv_image_create(scr);
    lv_image_set_src(face_img, face_buf);
    lv_obj_align(face_img, LV_ALIGN_CENTER, 0, 10);
    lv_obj_set_style_transform_pivot_x(face_img, CAT_FACE_SIZE / 2, 0);
    lv_obj_set_style_transform_pivot_y(face_img, CAT_FACE_SIZE / 2, 0);
    lv_obj_set_clickable(face_img, true);
    lv_obj_add_event_cb(face_img, on_face_clicked, LV_EVENT_PRESSED, NULL);

    /* 吹き出しの言葉（左）。40 px の字を 2.5 倍にする */
    speech_label = lv_label_create(scr);
    lv_obj_set_style_text_font(speech_label, &lv_font_montserrat_40, 0);
    lv_obj_set_style_transform_scale(speech_label, 640, 0);
    lv_obj_set_style_transform_pivot_x(speech_label, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(speech_label, LV_PCT(50), 0);
    lv_obj_set_style_text_color(speech_label, lv_color_hex(0xFFE7B0), 0);
    lv_label_set_text(speech_label, "Nya?");
    lv_obj_align(speech_label, LV_ALIGN_CENTER, -560, 0);

    /* 数（右） */
    count_label = lv_label_create(scr);
    lv_obj_set_style_text_font(count_label, &lv_font_montserrat_40, 0);
    lv_obj_set_style_text_color(count_label, lv_color_hex(0xD8D4E8), 0);
    lv_obj_set_style_text_line_space(count_label, 18, 0);
    lv_obj_align(count_label, LV_ALIGN_CENTER, 560, -20);
    update_count();

    lv_obj_t *hint = lv_label_create(scr);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x8F89A8), 0);
    lv_label_set_text(hint, "Any key: Nya    Enter: Shaa");
    lv_obj_align(hint, LV_ALIGN_CENTER, 560, 90);

    mode_label = lv_label_create(scr);
    lv_obj_set_style_text_font(mode_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(mode_label, lv_color_hex(0x8F89A8), 0);
    lv_obj_align(mode_label, LV_ALIGN_BOTTOM_LEFT, 24, -18);

    lv_obj_t *quit_btn = lv_button_create(scr);
    lv_obj_set_size(quit_btn, 72, 72);
    lv_obj_align(quit_btn, LV_ALIGN_TOP_RIGHT, -16, 16);
    lv_obj_set_style_radius(quit_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(quit_btn, lv_color_hex(0x3A3450), 0);
    lv_obj_set_style_shadow_width(quit_btn, 0, 0);
    lv_obj_add_event_cb(quit_btn, on_quit_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *x = lv_label_create(quit_btn);
    lv_obj_set_style_text_font(x, &lv_font_montserrat_28, 0);
    lv_label_set_text(x, LV_SYMBOL_CLOSE);
    lv_obj_center(x);

    cat_face_random(&face, NULL, &rng);
    show_face();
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
        hiss();
    else
        meow();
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
            hiss();
        else if (act_seen)
            meow();
    }
    act_seen = enter_seen = false;
    keys_source_poll();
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
        if (opt.hiss) {
            cat_face_t angry;
            cat_face_hiss(&angry, &face, &rng);
            face = angry;
            show_face();
            lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(BG_HISS), 0);
            lv_label_set_text(speech_label, "SHAAA!!");
            lv_obj_set_style_text_color(speech_label, lv_color_hex(0xFF6B6B), 0);
        }
        lv_label_set_text(mode_label, "Keyboard mode: typing to the PC");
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
    lv_timer_create(poll_cb, 10, NULL);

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
