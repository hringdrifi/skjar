#include <ctype.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
#include "keys_source.h"
#include "link.h"
#include "serial_port.h"
#include "platform.h"
#include "mic.h"
#include "morse.h"
#define SCREEN_W 1920
#define SCREEN_H 480
static struct {
    int rotate, zoom;
    const char *fb_path, *vt_path, *touch_path, *link, *device, *out;
} opt;
#if defined(SKJAR_UI_SDL)

static int create_display(void)
{
    lv_tick_set_cb(platform_now_ms);
    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    if (!disp)
        return -1;
    lv_sdl_window_set_title(disp, "SKJAR Morse");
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
    lv_display_t *disp = lv_windows_create_display(L"SKJAR Morse", SCREEN_W, SCREEN_H, opt.zoom, true, true);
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
            fprintf(stderr,
                    "the screen is in use (skjar-ui?). Open the console first: System > Open console\n");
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
        LV_DISPLAY_ROTATION_0,
        LV_DISPLAY_ROTATION_90,
        LV_DISPLAY_ROTATION_180,
        LV_DISPLAY_ROTATION_270,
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

enum {
    TX,
    RX,
    KEY,
    SEND,
    COPY,
    LANG,
    TRACK,
    SPEED,
    USB,
    CLEAR,
    PLAY,
    NEXT,
    EXIT,
    LOW,
    HIGH,
    SLOW,
    FAST,
    LESS,
    MORE,
    DOT,
    STRAIGHT,
    DASH,
    COUNT
};
static int mode = TX, hz = 700, wpm = 18, volume = 30, held;
static bool jp, track = true, adaptive = true, usb, mic_ok, audio_ok, gate, invalid;
static volatile sig_atomic_t quit;
static Reader reader;
static Detector detector;
static char text[128], feedback[80], sequence[4096];
static const char *target;
static unsigned clock_ms, paddle_end;
static int mic_count, score, attempts;
static int16_t samples[BLOCK];
static lv_obj_t *buttons[COUNT], *labels[COUNT], *readout, *stats, *hint, *status, *canvas;
#define WIDTH 1460
static uint32_t pixels[100][WIDTH];

// Only the audio thread advances playback. UI updates are guarded by audio_lock.
static struct {
    int remaining, index, frames, hz, vol;
    bool manual, active;
} tone;
static void render_audio(int16_t *out, int frames)
{
    static double phase;
    static float gain;
    for (int i = 0; i < frames; i++) {
        bool on = tone.manual;
        if (tone.remaining) {
            on = sequence[tone.index / tone.frames];
            tone.index++;
            tone.remaining--;
        }
        tone.active = on;
        gain += (on ? 1.f - gain : -gain) * 0.025f;
        phase += 6.283185307 * tone.hz / 48000;
        if (phase > 6.283185307)
            phase -= 6.283185307;
        out[2 * i] = out[2 * i + 1] = (int16_t)(sin(phase) * gain * tone.vol * 200);
    }
}
static bool playing(void)
{
    audio_lock();
    bool value = tone.remaining != 0;
    audio_unlock();
    return value;
}
static void play(const char *s)
{
    audio_lock();
    int n = encode(s, jp, sequence);
    invalid = n < 1;
    tone.frames = 48 * (1200 / wpm);
    tone.index = 0;
    tone.remaining = invalid ? 0 : n * tone.frames;
    audio_unlock();
}
static void clear_message(void)
{
    audio_lock();
    tone.remaining = 0;
    tone.manual = tone.active = false;
    audio_unlock();
    reader = (Reader){.unit = 1200 / wpm, .adaptive = adaptive && mode == RX};
    detector = (Detector){0};
    clock_ms = mic_count = held = 0;
    paddle_end = 0;
    gate = invalid = false;
    text[0] = feedback[0] = 0;
}
static void challenge(void)
{
    clear_message();
    target = symbol(rand() % (jp ? 48 : 36), jp);
    if (mode == COPY)
        play(target);
}
static void select_mode(int next)
{
    memset(pixels, 0, sizeof pixels);

    if (mic_ok)
        mic_close();
    mode = next;
    usb = false;
    score = attempts = 0;
    mic_ok = mode == RX && mic_open(opt.device);
    if (mode == SEND || mode == COPY)
        challenge();
    else
        clear_message();
}
static void append(const char *s)
{
    size_t n = strlen(s), len = strlen(text);
    if (len + n >= sizeof text)
        memmove(text, text + n, len - n + 1);
    strcat(text, s);
}
static void grade(const char *answer)
{
    if (feedback[0])
        return;
    bool ok = !strcmp(answer, target);
    attempts++;
    score += ok;
    snprintf(feedback, sizeof feedback, "%s  /  %s   %s    %d of %d", ok ? "CORRECT" : "TRY AGAIN", target,
             code(target, jp), score, attempts);
}
static void receive(bool on, unsigned now)
{
    const char *s = read_edge(&reader, on, now, jp);
    if (!s)
        return;
    if (mode == SEND) {
        if (*s != ' ' && !feedback[0]) {
            append(s);
            grade(s);
        }
        return;
    }
    if (jp && *text)
        append(" ");
    append(jp && *s == ' ' ? "/" : s);
    if (mode == KEY && usb && !jp && (isalnum((unsigned char)*s) || *s == ' ')) {
        char body[16], line[64];
        snprintf(body, sizeof body, "CW,%u", (unsigned char)*s);
        size_t n = link_format(line, sizeof line, body);
        if (!n || serial_write(line, n) != (int)n)
            usb = false;
    }
}
static void action(int id)
{
    if (id <= COPY) {
        if (id != mode)
            select_mode(id);
        return;
    }
    switch (id) {
    case EXIT:
        quit = 1;
        break;
    case CLEAR:
        clear_message();
        break;
    case NEXT:
        if (mode >= SEND)
            challenge();
        break;
    case LANG:
        jp = !jp;
        select_mode(mode);
        break;
    case USB:
        if (mode == KEY && !jp && serial_is_open()) {
            usb = !usb;
            clear_message();
        }
        break;
    case TRACK:
        track = !track;
        break;
    case SPEED:
        adaptive = !adaptive;
        reader.adaptive = adaptive && mode == RX;
        reader.unit = 1200 / wpm;
        break;
    case LOW:
        if (hz > 300)
            hz -= 50;
        track = false;
        break;
    case HIGH:
        if (hz < 1200)
            hz += 50;
        track = false;
        break;
    case SLOW:
    case FAST:
        wpm += id == FAST ? 1 : -1;
        if (wpm < 5)
            wpm = 5;
        if (wpm > 40)
            wpm = 40;
        reader.unit = 1200 / wpm;
        break;
    case LESS:
        if (volume)
            volume -= 5;
        break;
    case MORE:
        if (volume < 100)
            volume += 5;
        break;
    case PLAY:
        if (playing()) {
            audio_lock();
            tone.remaining = 0;
            audio_unlock();
        } else if (mode == TX)
            play(text);
        else if (mode == COPY || mode == SEND)
            play(target);
        break;
    }
}
static void key(uint32_t c)
{
    if (c == KEYS_ESC) {
        quit = 1;
        return;
    }
    if (c == KEYS_TAB) {
        select_mode((mode + 1) % 5);
        return;
    }
    if (c == KEYS_BACKSPACE) {
        if (*text)
            text[strlen(text) - 1] = 0;
        invalid = false;
        return;
    }
    if (c == KEYS_ENTER) {
        if (mode >= SEND && feedback[0])
            challenge();
        else if (mode == COPY && *text)
            grade(text);
        else
            action(PLAY);
        return;
    }
    if ((mode == TX || mode == COPY) && c >= 32 && c < 127 && strlen(text) < sizeof text - 1) {
        char ch[2] = {(char)toupper((int)c), 0};
        if (c == ' ' || code(ch, false)) {
            append(ch);
            invalid = false;
        }
    }
}
static void touch(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t ev = lv_event_get_code(e);
    if (id >= DOT) {
        if (ev == LV_EVENT_PRESSED)
            held = id == DOT ? 2 : id == DASH ? 4 : 1;
        if (ev == LV_EVENT_RELEASED || ev == LV_EVENT_PRESS_LOST)
            held = 0;
    } else if (ev == LV_EVENT_CLICKED)
        action(id);
}
static lv_obj_t *label(int x, int y, int w, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(lv_screen_active());
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}
static void button(int i, int x, int y, int w, int h, const char *name)
{
    lv_obj_t *b = buttons[i] = lv_button_create(lv_screen_active());
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 9, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x18312e), 0);
    lv_obj_set_style_text_color(b, lv_color_hex(0xd4efdb), 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(b, touch, LV_EVENT_ALL, (void *)(intptr_t)i);
    labels[i] = lv_label_create(b);
    lv_label_set_text(labels[i], name);
    lv_obj_center(labels[i]);
}
static void build(void)
{
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x071411), 0);
    lv_label_set_text(label(32, 22, 220, &lv_font_montserrat_40, 0xffbf60), "MORSE");
    const char *names[] = {"TX",       "RX",  "KEY",   "TRAIN TX", "TRAIN RX", "ABC", "AUTO Hz",
                           "AUTO WPM", "USB", "CLEAR", "PLAY",     "NEXT",     "EXIT"};
    for (int i = 0; i <= EXIT; i++)
        button(i, 236 + 128 * i, 16, 120, 62, names[i]);
    canvas = lv_canvas_create(lv_screen_active());
    lv_canvas_set_buffer(canvas, pixels, WIDTH, 100, LV_COLOR_FORMAT_XRGB8888);
    lv_obj_set_pos(canvas, 30, 104);
    stats = label(1516, 114, 366, &lv_font_montserrat_28, 0x7af8b4);
    status = label(32, 220, 1850, &lv_font_montserrat_20, 0x75c59e);
    readout = label(30, 257, 1850, &lv_font_montserrat_40, 0xffd195);
    hint = label(32, 321, 1850, &lv_font_montserrat_28, 0xc2e9d2);
    const char *controls[] = {
        "Hz -", "Hz +", "WPM -", "WPM +", "VOL -", "VOL +", "F    .", "SPACE    /    KEY", "J    -"};
    for (int i = 0; i < 9; i++)
        button(LOW + i, 30 + 207 * i, 380, 198, 78, controls[i]);
}
static void highlight(int id, bool on)
{
    lv_obj_set_style_bg_color(buttons[id], lv_color_hex(on ? 0x156447 : 0x18312e), 0);
}
static void enable(int id, bool enabled)
{
    if (enabled)
        lv_obj_remove_state(buttons[id], LV_STATE_DISABLED);
    else
        lv_obj_add_state(buttons[id], LV_STATE_DISABLED);
}
static void draw(void)
{
    for (int y = 0; y < 100; y++) {
        uint32_t *row = pixels[y];
        memmove(row, row + 6, (WIDTH - 6) * sizeof *row);
        int bin = 18 - y / 4;
        int v = y >= 80      ? (gate ? 255 : 0)
                : y >= 76    ? 0
                : mode == RX ? (int)(detector.levels[bin] / 12)
                             : (gate && bin == (hz - 300) / 50 ? 220 : 0);
        if (v > 255)
            v = 255;
        uint32_t color = y >= 80 && gate ? 0xffbe57 : 0x061511;
        if (y < 76)
            color = 0x061511 + ((v * 220 / 255) << 8) + v / 3;
        for (int x = WIDTH - 6; x < WIDTH; x++)
            row[x] = 0xff000000u | color;
    }
    lv_obj_invalidate(canvas);
    bool busy = playing();
    for (int i = 0; i <= COPY; i++)
        highlight(i, i == mode);
    enable(USB, mode == KEY && !jp && serial_is_open());
    enable(TRACK, mode == RX);
    enable(SPEED, mode == RX);
    enable(PLAY, mode == TX || mode >= SEND);
    enable(NEXT, mode >= SEND);
    for (int i = DOT; i <= DASH; i++)
        enable(i, mode == KEY || mode == SEND);

    highlight(TRACK, track && mode == RX);
    highlight(SPEED, adaptive && mode == RX);
    highlight(USB, usb);
    lv_label_set_text(labels[USB], usb ? "USB ON" : "USB OFF");
    lv_label_set_text(labels[LANG], jp ? "WABUN" : "ABC");
    lv_label_set_text(labels[PLAY], busy ? "STOP" : "PLAY");
    lv_label_set_text_fmt(stats, "%d Hz     %d WPM\nVOL %d%%    S %d",
                          mode == RX && track && detector.freq ? detector.freq : hz,
                          mode == RX && adaptive ? 1200 / reader.unit : wpm, volume,
                          mode == RX ? detector.strength
                          : gate     ? 100
                                     : 0);
    lv_label_set_text_fmt(status, "%s     /     %s     /     %s     /     %s     %s",
                          jp ? "WABUN" : "INTERNATIONAL",
                          mode == RX ? (mic_ok ? "LISTENING" : "MIC ERROR")
                          : busy     ? "PLAYING"
                                     : "STANDBY",
                          audio_ok && !audio_failed() ? "AUDIO OK" : "NO AUDIO",
                          serial_is_open() ? "UART" : "NO UART", reader.marks);
    size_t len = strlen(text);
    lv_label_set_text(readout, *text          ? text + (len > 43 ? len - 43 : 0)
                               : mode == SEND ? target
                               : mode == COPY ? "Listen and type"
                               : mode == TX   ? "_"
                                              : "...");
    const char *help =
        mode == TX
            ? (jp ? "KO N NI CHI WA    /    Enter to play" : "Type a message    /    Enter to play or stop")
        : mode == RX   ? "Microphone    /    Tune in 50 Hz steps or enable AUTO Hz"
        : mode == COPY ? "Enter to check    /    PLAY to repeat"
        : mode == SEND ? "Key the character above    /    PLAY for a hint"
                       : "Hold Space or use F and J    /    USB sends letters, digits and spaces";
    lv_label_set_text(hint, invalid ? "Empty or unsupported message" : *feedback ? feedback : help);
}
static void update(unsigned now, unsigned delta)
{
    keys_source_poll();
    if (mode == RX && mic_ok) {
        int16_t buf[4096];
        int n = mic_read(buf, 4096, delta);
        if (n < 0) {
            mic_close();
            mic_ok = false;
            gate = false;
        }
        for (int i = 0; i < n; i++) {
            samples[mic_count++] = buf[i];
            if (mic_count == BLOCK) {
                mic_count = 0;
                clock_ms += 10;
                gate = detect(&detector, samples, hz, track);
                receive(gate, clock_ms);
            }
        }
    }
    bool manual = false;
    if ((mode == KEY || mode == SEND) && !playing()) {
        int mask = held | keys_source_held(" fj");
        static bool last_dash;
        if (mask & 1) {
            manual = true;
            paddle_end = 0;
        } else if (paddle_end && (int32_t)(paddle_end - now) > 0)
            manual = true;
        else if ((mask & 6) && (!paddle_end || (int32_t)(now - paddle_end) >= reader.unit)) {
            last_dash = (mask & 6) == 6 ? !last_dash : (mask & 4) != 0;
            paddle_end = now + reader.unit * (last_dash ? 3 : 1);
            manual = true;
        }
        receive(manual, now);
    }
    audio_lock();
    tone.hz = hz;
    tone.vol = volume;
    tone.manual = manual;
    if (mode != RX)
        gate = manual || tone.active;
    if (audio_failed()) {
        tone.remaining = 0;
        tone.active = false;
    }
    audio_unlock();
    static unsigned last_draw, last_led;
    static bool lit;
    if (now - last_draw >= 30) {
        draw();
        last_draw = now;
    }
    if (serial_is_open() && (lit != gate || now - last_led > 160)) {
        uint8_t rgb[42][3] = {0};
        if (gate)
            for (int i = 0; i < 42; i++) {
                rgb[i][0] = mode == RX ? 0 : 160;
                rgb[i][1] = 112;
                rgb[i][2] = mode == RX ? 64 : 0;
            }
        link_send_leds_rgb(rgb, now);
        last_led = now;
        lit = gate;
    }
}
static void stop(int sig)
{
    (void)sig;
    quit = 1;
}
int main(int argc, char **argv)
{
    opt.zoom = 100;
#if defined(SKJAR_UI_FBDEV)
    opt.rotate = 90;
    opt.fb_path = "/dev/fb0";
    opt.vt_path = "/dev/tty1";
    opt.link = "/dev/serial0";
#endif
    for (int i = 1; i < argc; i += 2) {
        if (i + 1 >= argc)
            return 2;
        const char *k = argv[i], *v = argv[i + 1];
        if (!strcmp(k, "--rotate"))
            opt.rotate = atoi(v);
        else if (!strcmp(k, "--zoom"))
            opt.zoom = atoi(v);
        else if (!strcmp(k, "--fb"))
            opt.fb_path = v;
        else if (!strcmp(k, "--vt"))
            opt.vt_path = strcmp(v, "-") ? v : NULL;
        else if (!strcmp(k, "--touch"))
            opt.touch_path = v;
        else if (!strcmp(k, "--device"))
            opt.device = v;
        else if (!strcmp(k, "--out"))
            opt.out = v;
        else if (!strcmp(k, "--link"))
            opt.link = v;
        else
            return 2;
    }
    if (opt.rotate < 0 || opt.rotate > 270 || opt.rotate % 90 || opt.zoom < 25 || opt.zoom > 400)
        return 2;
    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    lv_init();
    if (create_display())
        return 1;
    srand(platform_now_ms());
    if (opt.link && strcmp(opt.link, "-"))
        serial_open(opt.link);
    audio_ok = audio_open(render_audio, opt.out);
    build();
    select_mode(TX);
    draw();
    keys_source_open(lv_display_get_default(), key);
    keys_source_set_extended(true);
    keys_source_enable(true);
    unsigned last = platform_now_ms();
    while (!quit && lv_display_get_default()) {
        unsigned now = platform_now_ms();
        if (now - last >= 5) {
            update(now, now - last);
            last = now;
        }
        lv_timer_handler();
        platform_sleep_ms(2);
    }
    if (mic_ok)
        mic_close();
    audio_close();
    if (serial_is_open()) {
        uint8_t off[42] = {0};
        link_send_leds(off);
        serial_close();
    }
    restore_console();
    return 0;
}
