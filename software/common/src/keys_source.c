#include "keys_source.h"

#include <stdio.h>
#include <string.h>

static keys_cb_t callback;
static bool enabled;
static bool extended;   /* ↑ ↓ と Tab も渡す */
static bool suppress_repeat;
static bool editor;     /* 修飾キー、Home などのキー、どのキーでも繰り返し（skjar-write） */

void keys_source_set_extended(bool on)
{
    extended = on;
}

void keys_source_suppress_repeat(bool on)
{
    suppress_repeat = on;
}

void keys_source_set_editor(bool on)
{
    editor = on;
    if (on)
        extended = true;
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
static bool ctrl_left, ctrl_right;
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

/* 文字のキーがあり、位置を絶対値で出さない（タッチパネルでない）もの。EV_ABS があるだけでは外さない：
 * SKJÁR のキーボードは Consumer Control（音量キーなど）と 1 つのデバイスになり、ABS_VOLUME を持つ（2026-12-26、CM0） */
static bool is_keyboard(int fd)
{
    unsigned long abs_bits[ABS_MAX / (8 * sizeof(long)) + 1];
    unsigned long key_bits[KEY_MAX / (8 * sizeof(long)) + 1];
    memset(abs_bits, 0, sizeof abs_bits);
    memset(key_bits, 0, sizeof key_bits);
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs_bits), abs_bits) >= 0
        && (BIT_SET(abs_bits, ABS_X) || BIT_SET(abs_bits, ABS_MT_POSITION_X)))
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
    ctrl_left = ctrl_right = false;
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

/* 編集用（keys_source_set_editor）：修飾キーを重ねて渡す */
static void handle_editor_key(unsigned code)
{
    bool shift = shift_left || shift_right;
    bool ctrl = ctrl_left || ctrl_right;
    uint32_t mods = (shift ? KEYS_SHIFT : 0) | (ctrl ? KEYS_CTRL : 0);
    uint32_t key = 0;
    switch (code) {
    case KEY_BACKSPACE: key = KEYS_BACKSPACE; break;
    case KEY_ENTER:
    case KEY_KPENTER:   key = KEYS_ENTER; break;
    case KEY_ESC:       key = KEYS_ESC; break;
    case KEY_TAB:       key = KEYS_TAB; break;
    case KEY_LEFT:      key = KEYS_LEFT; break;
    case KEY_RIGHT:     key = KEYS_RIGHT; break;
    case KEY_UP:        key = KEYS_UP; break;
    case KEY_DOWN:      key = KEYS_DOWN; break;
    case KEY_HOME:      key = KEYS_HOME; break;
    case KEY_END:       key = KEYS_END; break;
    case KEY_PAGEUP:    key = KEYS_PGUP; break;
    case KEY_PAGEDOWN:  key = KEYS_PGDN; break;
    case KEY_DELETE:    key = KEYS_DELETE; break;
    default: break;
    }
    if (key) {
        callback(key | mods);
        return;
    }
    if (code >= sizeof plain)
        return;
    if (ctrl) {
        if (plain[code])
            callback((uint32_t)plain[code] | mods);
    } else {
        char c = shift ? shifted[code] : plain[code];
        if (c)
            callback((uint32_t)c);
    }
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
    if (ev->code == KEY_LEFTCTRL) {
        ctrl_left = ev->value != 0;
        return;
    }
    if (ev->code == KEY_RIGHTCTRL) {
        ctrl_right = ev->value != 0;
        return;
    }
    if (ev->value == 0 || (suppress_repeat && ev->value == 2 && ev->code != KEY_BACKSPACE))
        return;
    if (editor) {
        handle_editor_key(ev->code);    /* 繰り返し（value 2）も渡す */
        return;
    }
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

#if defined(SKJAR_UI_WINDOWS)
#include <windows.h>

static HWND window;

static bool vk_down(int vk)
{
    return (GetKeyState(vk) & 0x8000) != 0;
}

static uint32_t current_mods(void)
{
    return (vk_down(VK_SHIFT) ? KEYS_SHIFT : 0) | (vk_down(VK_CONTROL) ? KEYS_CTRL : 0);
}
#else
static uint32_t current_mods(void)
{
    return 0;
}
#endif

/* 編集用（keys_source_set_editor）：修飾キーを重ねて渡す */
static void editor_key(uint32_t key)
{
    uint32_t mods = current_mods();
    uint32_t out = 0;
    switch (key) {
    case LV_KEY_BACKSPACE: out = KEYS_BACKSPACE; break;
    case LV_KEY_ENTER:     out = KEYS_ENTER; break;
    case LV_KEY_ESC:       out = KEYS_ESC; break;
    case LV_KEY_LEFT:      out = KEYS_LEFT; break;
    case LV_KEY_RIGHT:     out = KEYS_RIGHT; break;
    case LV_KEY_UP:        out = KEYS_UP; break;
    case LV_KEY_DOWN:      out = KEYS_DOWN; break;
    case LV_KEY_HOME:      out = KEYS_HOME; break;
    case LV_KEY_END:       out = KEYS_END; break;
    case LV_KEY_DEL:       out = KEYS_DELETE; break;
    case LV_KEY_PREV:      out = KEYS_PGUP; break;
    case LV_KEY_NEXT:
        /* LVGL の Windows のドライバは、Tab と PageDown をどちらも LV_KEY_NEXT にする */
#if defined(SKJAR_UI_WINDOWS)
        out = vk_down(VK_NEXT) ? KEYS_PGDN : KEYS_TAB;
#else
        out = KEYS_TAB;
#endif
        break;
    default: break;
    }
    if (out)
        callback(out | mods);
    else if (key >= 0x20 && key <= 0x7E)
        callback((mods & KEYS_CTRL) ? (key | mods) : key);     /* Ctrl ＋ Space など */
}

/* LVGL は、LV_KEY_NEXT（Tab、PageDown）と LV_KEY_PREV（PageUp）を、部品の間でフォーカスを移すのに使い、
 * 部品には渡さない。ほかの番号に替えて素通りさせ、key_event_cb で戻す（番号は Unicode の私用領域） */
#define PASS_NEXT 0xE000u
#define PASS_PREV 0xE001u

static lv_key_t pass_focus_keys(lv_indev_t *indev, lv_key_t key)
{
    (void)indev;
    return key == LV_KEY_NEXT ? PASS_NEXT : key == LV_KEY_PREV ? PASS_PREV : key;
}

/* LVGL は、キーボードのキーを「選ばれている部品」に渡す。見えない部品を 1 つ作って、それに受けさせる */
static void key_event_cb(lv_event_t *e)
{
    if (!enabled || !callback)
        return;
    uint32_t key = lv_event_get_key(e);
    if (key == PASS_NEXT)
        key = LV_KEY_NEXT;
    else if (key == PASS_PREV)
        key = LV_KEY_PREV;
    if (editor) {
        editor_key(key);
        return;
    }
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
    window = lv_windows_get_display_window_handle(disp);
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
    lv_indev_set_key_remap_cb(indev, pass_focus_keys);
}

void keys_source_enable(bool on)
{
    enabled = on;
}

void keys_source_poll(void)
{
#if defined(SKJAR_UI_WINDOWS)
    /* Ctrl ＋ 英字は、LVGL の Windows のドライバが捨てる（WM_CHAR の制御文字）。編集用のときは、
     * キーの状態を見て、押した瞬間を拾う（窓が前に出ているときだけ） */
    static bool was_down[26];
    if (!enabled || !callback || !editor)
        return;
    bool active = window && GetForegroundWindow() == window && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
    for (int i = 0; i < 26; i++) {
        bool down = active && (GetAsyncKeyState('A' + i) & 0x8000);
        if (down && !was_down[i])
            callback((uint32_t)('a' + i) | KEYS_CTRL | ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? KEYS_SHIFT : 0));
        was_down[i] = down;
    }
#endif
}

#endif

#if defined(SKJAR_UI_SDL)
#include LV_SDL_INCLUDE_PATH
#endif

uint32_t keys_source_held(const char *letters)
{
    if (!enabled)
        return 0;
    uint32_t mask = 0;
#if defined(SKJAR_UI_FBDEV)
    for (int i = 0; i < fd_count; i++) {
        unsigned long bits[KEY_MAX / (8 * sizeof(long)) + 1] = {0};
        if (ioctl(fds[i], EVIOCGKEY(sizeof bits), bits) < 0)
            continue;
        for (unsigned code = KEY_Q; code <= KEY_SPACE; code++) {
            if (!BIT_SET(bits, code) || !plain[code])
                continue;
            const char *key = strchr(letters, plain[code]);
            if (key && key - letters < 32)
                mask |= 1u << (key - letters);
        }
    }
#else
#if defined(SKJAR_UI_WINDOWS)
    if (!window || GetForegroundWindow() != window)
        return 0;
#else
    if (!SDL_GetKeyboardFocus())
        return 0;
    const Uint8 *state = SDL_GetKeyboardState(NULL);
#endif
    for (int i = 0; i < 32 && letters[i]; i++) {
        int index = letters[i] - 'a';
        if (letters[i] != ' ' && (index < 0 || index >= 26))
            continue;
#if defined(SKJAR_UI_WINDOWS)
        if (GetAsyncKeyState(letters[i] == ' ' ? VK_SPACE : 'A' + index) & 0x8000)
#else
        if (state[letters[i] == ' ' ? SDL_SCANCODE_SPACE : SDL_SCANCODE_A + index])
#endif
            mask |= 1u << i;
    }
#endif
    return mask;
}
