#include "keys_source.h"

#include <stdio.h>
#include <string.h>

static keys_cb_t callback;
static bool enabled;
static bool extended;   /* ↑ ↓ と Tab も渡す */

void keys_source_set_extended(bool on)
{
    extended = on;
}

#if defined(SKJAR_UI_FBDEV)

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define MAX_KEYBOARDS  4
#define RESCAN_MS      2000     /* キーボードが 1 つも開けていない間、探し直す間隔 */
#define BIT_SET(bits, n) ((bits)[(n) / (8 * sizeof(long))] & (1UL << ((n) % (8 * sizeof(long)))))

static int fds[MAX_KEYBOARDS];
static int fd_count;
static bool shift_left, shift_right;
static uint32_t last_scan_ms;

/* US 配列。添字は Linux のキーコード（KEY_1 = 2 … KEY_SPACE = 57）。0 は文字でないキー */
static const char plain[58] = {
    0, 0, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 0, 0,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 0, 0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, 0, 0, ' ',
};
static const char shifted[58] = {
    0, 0, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 0, 0,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 0, 0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, 0, 0, ' ',
};

/* 文字のキーがあり、座標が絶対値でない（タッチパネルでない）もの */
static bool is_keyboard(int fd)
{
    unsigned long ev_bits[EV_MAX / (8 * sizeof(long)) + 1];
    unsigned long key_bits[KEY_MAX / (8 * sizeof(long)) + 1];
    memset(ev_bits, 0, sizeof ev_bits);
    memset(key_bits, 0, sizeof key_bits);
    if (ioctl(fd, EVIOCGBIT(0, sizeof ev_bits), ev_bits) < 0 || BIT_SET(ev_bits, EV_ABS))
        return false;
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key_bits), key_bits) < 0)
        return false;
    return BIT_SET(key_bits, KEY_A) && BIT_SET(key_bits, KEY_Z) && BIT_SET(key_bits, KEY_SPACE);
}

static void close_all(void)
{
    for (int i = 0; i < fd_count; i++) {
        ioctl(fds[i], EVIOCGRAB, 0);
        close(fds[i]);
    }
    fd_count = 0;
    shift_left = shift_right = false;
}

static void scan(void)
{
    last_scan_ms = lv_tick_get();
    DIR *d = opendir("/dev/input");
    if (!d)
        return;
    struct dirent *e;
    while (fd_count < MAX_KEYBOARDS && (e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "event", 5) != 0)
            continue;
        char path[300];
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (!is_keyboard(fd)) {
            close(fd);
            continue;
        }
        /* 独り占めする（仮想端末に同じキーが入らないように）。できなくても読む */
        if (ioctl(fd, EVIOCGRAB, 1) != 0)
            fprintf(stderr, "keys: cannot grab %s: %s\n", path, strerror(errno));
        fprintf(stderr, "keys: reading %s\n", path);
        fds[fd_count++] = fd;
    }
    closedir(d);
    if (fd_count == 0)
        fprintf(stderr, "keys: no keyboard device yet\n");
}

static void handle_event(const struct input_event *ev)
{
    if (ev->type != EV_KEY)
        return;
    if (ev->code == KEY_LEFTSHIFT) {
        shift_left = ev->value != 0;
        return;
    }
    if (ev->code == KEY_RIGHTSHIFT) {
        shift_right = ev->value != 0;
        return;
    }
    if (ev->value == 0)
        return;     /* 離した */
    /* 押しっぱなしの繰り返し（value 2）は Backspace だけ */
    if (ev->code == KEY_BACKSPACE) {
        callback(KEYS_BACKSPACE);
        return;
    }
    if (ev->value != 1)
        return;
    if (ev->code == KEY_ENTER || ev->code == KEY_KPENTER)
        callback(KEYS_ENTER);
    else if (ev->code == KEY_ESC)
        callback(KEYS_ESC);
    else if (ev->code == KEY_LEFT)
        callback(KEYS_LEFT);
    else if (ev->code == KEY_RIGHT)
        callback(KEYS_RIGHT);
    else if (ev->code == KEY_UP || ev->code == KEY_DOWN || ev->code == KEY_TAB) {
        if (extended)
            callback(ev->code == KEY_UP ? KEYS_UP : ev->code == KEY_DOWN ? KEYS_DOWN : KEYS_TAB);
    }
    else if (ev->code < sizeof plain) {
        char c = (shift_left || shift_right) ? shifted[ev->code] : plain[ev->code];
        if (c)
            callback((uint32_t)c);
    }
}

void keys_source_open(lv_display_t *disp, keys_cb_t cb)
{
    (void)disp;
    callback = cb;
}

void keys_source_enable(bool on)
{
    if (on == enabled)
        return;
    enabled = on;
    /* やめるときは閉じる（独り占めを解く） */
    if (on)
        scan();
    else
        close_all();
}

void keys_source_poll(void)
{
    if (!enabled || !callback)
        return;
    if (fd_count == 0) {
        if (lv_tick_elaps(last_scan_ms) >= RESCAN_MS)
            scan();
        return;
    }
    for (int i = 0; i < fd_count; i++) {
        struct input_event ev;
        ssize_t r;
        while ((r = read(fds[i], &ev, sizeof ev)) == (ssize_t)sizeof ev)
            handle_event(&ev);
        if (r < 0 && errno != EAGAIN && errno != EINTR) {
            /* デバイスがなくなった（RP2040 が起動し直した、USB のキーボードを抜いた）：開き直す */
            fprintf(stderr, "keys: read failed (%s), reopening\n", strerror(errno));
            close_all();
            last_scan_ms = lv_tick_get();
            return;
        }
    }
}

#else /* Windows、SDL：窓に打ったキーを LVGL のキーボードの入力から読む */

/* LVGL は、キーボードのキーを「選ばれている部品」に渡す。見えない部品を 1 つ作って、それに受けさせる */
static void key_event_cb(lv_event_t *e)
{
    if (!enabled || !callback)
        return;
    uint32_t key = lv_event_get_key(e);
    if (key == LV_KEY_BACKSPACE)
        callback(KEYS_BACKSPACE);
    else if (key == LV_KEY_ENTER)
        callback(KEYS_ENTER);
    else if (key == LV_KEY_ESC)
        callback(KEYS_ESC);
    else if (key == LV_KEY_LEFT)
        callback(KEYS_LEFT);
    else if (key == LV_KEY_RIGHT)
        callback(KEYS_RIGHT);
    else if (key == LV_KEY_UP || key == LV_KEY_DOWN || key == LV_KEY_NEXT) {
        if (extended)
            callback(key == LV_KEY_UP ? KEYS_UP : key == LV_KEY_DOWN ? KEYS_DOWN : KEYS_TAB);
    }
    else if (key >= 0x20 && key <= 0x7E)
        callback(key);
}

void keys_source_open(lv_display_t *disp, keys_cb_t cb)
{
    callback = cb;
#if defined(SKJAR_UI_WINDOWS)
    lv_indev_t *indev = lv_windows_acquire_keypad_indev(disp);
#else
    (void)disp;
    lv_indev_t *indev = lv_sdl_keyboard_create();
#endif
    if (!indev) {
        fprintf(stderr, "keys: no keyboard input\n");
        return;
    }
    lv_group_t *group = lv_group_create();
    lv_obj_t *sink = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(sink);
    lv_obj_set_size(sink, 0, 0);
    lv_obj_add_event_cb(sink, key_event_cb, LV_EVENT_KEY, NULL);
    lv_group_add_obj(group, sink);
    lv_indev_set_group(indev, group);
}

void keys_source_enable(bool on)
{
    enabled = on;
}

void keys_source_poll(void)
{
}

#endif
