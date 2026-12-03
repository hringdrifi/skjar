/* SKJÁR 用の doomgeneric の移植層（個人用。Git には入れない）。
 *
 * 画面：/dev/fb0（32 bpp）に直接描く。パネルは 480 × 1920 の縦長なので、UI と同じく 90° 回して
 *       1920 × 480 の横長として使い、その中央に 640 × 480（4:3）で出す。
 * キー：evdev（/dev/input/event*）から読む。読んでいる間はキーボードを占有するので、
 *       打ったキーがコンソールのシェルに流れない。
 * タッチ：絵の右の余白に武器ボタン（1〜7）を出す。触っている間、数字キー '1'〜'7' を押したことにする。
 * 音  ：doomgeneric の SDL2_mixer 用の部品（i_sdlsound.c / i_sdlmusic.c）が出す。ここでは、
 *       SDL が ALSA に直接出すことと、BGM（MIDI）のサウンドフォントの場所を環境変数で渡すだけ。
 *       音なしでビルドしたとき（NOSOUND=1）は、何も鳴らない。
 *
 * 使い方：skjar-doom [-rotate 0|90|180|270] [-fb <path>] [-vt <path>|-] [-wasd] [-audio <ALSA の名前>]
 *                    [Doom の引数...]
 *   -audio  ：音を出す ALSA のデバイス（例：plughw:1,0。aplay -l で番号を見る）。なければ default
 *   Doom の引数のうち音に関わるもの：-nomusic（BGM なし）、-nosfx（効果音なし）、-nosound（両方なし）
 *   -rotate ：初期値 90（UI の --rotate 90、コンソールの fbcon=rotate:3 と同じ向き。
 *             2026-12-03、4B とパネルで絵の向きとタッチの位置を確認）。HDMI のモニターなら 0
 *   -wasd   ：W / S で前後、A / D で旋回、Q / E で横移動（チートの文字入力とは両立しない）
 *
 * linux/input.h と doomkeys.h は KEY_ENTER などの名前がぶつかるので、doomkeys.h は読み込まず、
 * Doom 側のキーの値をここに DK_ として書く（値は doomkeys.h と同じ）。
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>

#include "doomgeneric.h"

#define DK_RIGHT     0xae
#define DK_LEFT      0xac
#define DK_UP        0xad
#define DK_DOWN      0xaf
#define DK_STRAFE_L  0xa0
#define DK_STRAFE_R  0xa1
#define DK_USE       0xa2
#define DK_FIRE      0xa3
#define DK_ESCAPE    27
#define DK_ENTER     13
#define DK_TAB       9
#define DK_F1        (0x80 + 0x3b)   /* F1〜F10 は連番 */
#define DK_F11       (0x80 + 0x57)
#define DK_F12       (0x80 + 0x58)
#define DK_BACKSPACE 0x7f
#define DK_PAUSE     0xff
#define DK_RSHIFT    (0x80 + 0x36)
#define DK_RALT      (0x80 + 0x38)

/* ---- 設定（main で決める） ---- */
static int opt_rotate = 90;
static const char *opt_fb = "/dev/fb0";
static const char *opt_vt = "/dev/tty1";
static int opt_wasd = 0;

/* ---- 画面 ---- */
static uint8_t *fb_mem = NULL;
static size_t fb_len = 0;
static int fb_stride = 0;       /* 1 行のバイト数 */
static int rect_x, rect_y, rect_w, rect_h;  /* フレームバッファ上の、絵を出す範囲 */
static uint32_t *src_index = NULL;          /* 範囲の各画素が、DG_ScreenBuffer のどこを写すか */
static uint32_t *line_buf = NULL;
static int vt_fd = -1;
static int scr_lw, scr_lh;      /* 横長にした画面の大きさ */
static int fb_xres, fb_yres;    /* フレームバッファの大きさ */

/* 武器ボタン（1〜7）。絵の右の余白に、横 4 × 縦 2 で並べる。余白が狭ければ出さない（btn_w = 0） */
#define BUTTONS 7
#define BTN_COLS 4
#define BTN_ROWS 2
static int btn_x, btn_y, btn_w, btn_h;      /* 左上のボタンの位置と、1 個の大きさ（横長の座標） */

/* 横長にした画面の座標（lx, ly）を、フレームバッファの座標にする */
static void to_fb(int lw, int lh, int lx, int ly, int *px, int *py)
{
    switch (opt_rotate) {
    case 90:  *px = ly;          *py = lw - 1 - lx; break;
    case 180: *px = lw - 1 - lx; *py = lh - 1 - ly; break;
    case 270: *px = lh - 1 - ly; *py = lx;          break;
    default:  *px = lx;          *py = ly;          break;
    }
}

/* フレームバッファの座標を、横長にした画面の座標にする（to_fb の逆） */
static void from_fb(int lw, int lh, int px, int py, int *lx, int *ly)
{
    switch (opt_rotate) {
    case 90:  *lx = lw - 1 - py; *ly = px;          break;
    case 180: *lx = lw - 1 - px; *ly = lh - 1 - py; break;
    case 270: *lx = py;          *ly = lh - 1 - px; break;
    default:  *lx = px;          *ly = py;          break;
    }
}

/* 横長の座標で、四角を塗る */
static void fill(int x, int y, int w, int h, uint32_t colour)
{
    for (int ly = y; ly < y + h; ly++) {
        for (int lx = x; lx < x + w; lx++) {
            int px, py;
            to_fb(scr_lw, scr_lh, lx, ly, &px, &py);
            if (px < 0 || py < 0 || px >= fb_xres || py >= fb_yres)
                continue;
            memcpy(fb_mem + (size_t)py * fb_stride + (size_t)px * 4, &colour, 4);
        }
    }
}

/* 武器ボタンを 1 個描く。数字は 3 × 5 の点を拡大して描く（フォントを持たないため） */
static void button_draw(int n, int pressed)
{
    static const uint8_t glyph[BUTTONS][5] = {
        {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
        {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1},
    };
    if (!btn_w || !fb_mem)
        return;
    int x = btn_x + (n % BTN_COLS) * btn_w;
    int y = btn_y + (n / BTN_COLS) * btn_h;
    int s = (btn_w < btn_h ? btn_w : btn_h) / 10;   /* 点 1 個の大きさ */
    fill(x + 4, y + 4, btn_w - 8, btn_h - 8, pressed ? 0x00a03020 : 0x00303030);
    int gx = x + (btn_w - 3 * s) / 2, gy = y + (btn_h - 5 * s) / 2;
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < 3; c++)
            if ((glyph[n][r] >> (2 - c)) & 1)
                fill(gx + c * s, gy + r * s, s, s, 0x00e0e0e0);
}

static void screen_close(void)
{
    if (fb_mem) {
        memset(fb_mem, 0, fb_len);
        munmap(fb_mem, fb_len);
        fb_mem = NULL;
    }
    if (vt_fd >= 0) {
        ioctl(vt_fd, KDSETMODE, KD_TEXT);
        close(vt_fd);
        vt_fd = -1;
    }
}

static void on_signal(int sig)
{
    screen_close();
    _exit(128 + sig);
}

static void screen_open(void)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    int fd = open(opt_fb, O_RDWR);
    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fix) != 0) {
        fprintf(stderr, "skjar-doom: cannot open %s: %s\n", opt_fb, strerror(errno));
        exit(1);
    }
    if (var.bits_per_pixel != 32) {
        fprintf(stderr, "skjar-doom: %s is %u bpp, need 32 (software/os/devboard.md)\n",
                opt_fb, var.bits_per_pixel);
        exit(1);
    }
    if (var.red.offset != 16 || var.blue.offset != 0)
        fprintf(stderr, "skjar-doom: %s is not XRGB8888, colours will be wrong\n", opt_fb);

    fb_stride = (int)fix.line_length;
    fb_len = (size_t)fix.line_length * var.yres;
    fb_mem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (fb_mem == MAP_FAILED) {
        fb_mem = NULL;
        fprintf(stderr, "skjar-doom: cannot map %s: %s\n", opt_fb, strerror(errno));
        exit(1);
    }

    /* 横長にした画面の大きさと、その中央に置く 4:3 の絵の大きさ（640 × 480 の整数倍） */
    int swap = (opt_rotate == 90 || opt_rotate == 270);
    int lw = swap ? (int)var.yres : (int)var.xres;
    int lh = swap ? (int)var.xres : (int)var.yres;
    int k = lw / 640 < lh / 480 ? lw / 640 : lh / 480;
    if (k < 1) {
        fprintf(stderr, "skjar-doom: screen %dx%d is smaller than 640x480\n", lw, lh);
        exit(1);
    }
    int dw = 640 * k, dh = 480 * k;
    int ox = (lw - dw) / 2, oy = (lh - dh) / 2;
    scr_lw = lw;
    scr_lh = lh;
    fb_xres = (int)var.xres;
    fb_yres = (int)var.yres;

    /* 武器ボタンは、絵の右の余白いっぱいに並べる（パネルでは 640 × 480 → 1 個 160 × 240） */
    int side = lw - (ox + dw);
    if (side >= 320) {
        btn_x = ox + dw;
        btn_y = 0;
        btn_w = side / BTN_COLS;
        btn_h = lh / BTN_ROWS;
    }

    /* フレームバッファ上の範囲（絵の対角の 2 点を写して求める） */
    int ax, ay, bx, by;
    to_fb(lw, lh, ox, oy, &ax, &ay);
    to_fb(lw, lh, ox + dw - 1, oy + dh - 1, &bx, &by);
    rect_x = ax < bx ? ax : bx;
    rect_y = ay < by ? ay : by;
    rect_w = abs(bx - ax) + 1;
    rect_h = abs(by - ay) + 1;

    src_index = malloc(sizeof(uint32_t) * (size_t)rect_w * rect_h);
    line_buf = malloc(sizeof(uint32_t) * (size_t)rect_w);
    if (!src_index || !line_buf) {
        fprintf(stderr, "skjar-doom: out of memory\n");
        exit(1);
    }
    for (int j = 0; j < rect_h; j++) {
        for (int i = 0; i < rect_w; i++) {
            int lx, ly;
            from_fb(lw, lh, rect_x + i, rect_y + j, &lx, &ly);
            int sx = (lx - ox) * DOOMGENERIC_RESX / dw;
            int sy = (ly - oy) * DOOMGENERIC_RESY / dh;
            src_index[j * rect_w + i] = (uint32_t)(sy * DOOMGENERIC_RESX + sx);
        }
    }

    /* コンソールの文字とカーソルが絵の上に出ないよう、仮想端末をグラフィックモードにする */
    if (opt_vt) {
        vt_fd = open(opt_vt, O_RDWR | O_NOCTTY);
        if (vt_fd < 0 || ioctl(vt_fd, KDSETMODE, KD_GRAPHICS) != 0)
            fprintf(stderr, "skjar-doom: cannot switch %s to graphics mode: %s\n", opt_vt, strerror(errno));
    }
    atexit(screen_close);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGSEGV, on_signal);

    memset(fb_mem, 0, fb_len);
}

/* ---- キー ---- */
#define MAX_KEYBOARDS 8
#define QUEUE_SIZE 64

static int kbd_fd[MAX_KEYBOARDS];
static int kbd_count = 0;
static uint16_t queue[QUEUE_SIZE];
static unsigned queue_w = 0, queue_r = 0;

/* タッチパネル（マルチタッチのプロトコル B）。指ごとの位置を覚え、武器ボタンの上にあるかを見る */
#define MAX_SLOTS 10
static int touch_fd = -1;
static struct input_absinfo touch_ax, touch_ay;
static struct { int active, x, y; } slot[MAX_SLOTS];
static int cur_slot = 0;
static unsigned touch_mask = 0;     /* 今、指が乗っているボタン（ビット n がボタン n） */

static int has_bit(const unsigned long *bits, int n)
{
    return (bits[n / (8 * sizeof(long))] >> (n % (8 * sizeof(long)))) & 1;
}

static void queue_push(int pressed, unsigned char key)
{
    if (!key || (queue_w + 1) % QUEUE_SIZE == queue_r)
        return;
    queue[queue_w] = (uint16_t)((pressed << 8) | key);
    queue_w = (queue_w + 1) % QUEUE_SIZE;
}

/* 指の位置がそろったところ（SYN_REPORT）で、ボタンの押し・離しをキー '1'〜'7' にして送る。
 * Doom は押されている間のキーを見るので、指を離すまで押したままにする */
static void touch_report(void)
{
    unsigned mask = 0;
    for (int s = 0; s < MAX_SLOTS; s++) {
        if (!slot[s].active || !btn_w)
            continue;
        /* タッチの座標はパネルの向き（縦長）のまま届く。フレームバッファの座標にしてから回す */
        int px = (int)((long)(slot[s].x - touch_ax.minimum) * fb_xres / (touch_ax.maximum - touch_ax.minimum + 1));
        int py = (int)((long)(slot[s].y - touch_ay.minimum) * fb_yres / (touch_ay.maximum - touch_ay.minimum + 1));
        int lx, ly;
        from_fb(scr_lw, scr_lh, px, py, &lx, &ly);
        if (lx < btn_x || ly < btn_y || lx >= btn_x + BTN_COLS * btn_w || ly >= btn_y + BTN_ROWS * btn_h)
            continue;
        int n = (ly - btn_y) / btn_h * BTN_COLS + (lx - btn_x) / btn_w;
        if (n < BUTTONS)
            mask |= 1u << n;
    }
    for (int n = 0; n < BUTTONS; n++) {
        if ((mask ^ touch_mask) & (1u << n)) {
            int pressed = (mask >> n) & 1;
            queue_push(pressed, (unsigned char)('1' + n));
            button_draw(n, pressed);
        }
    }
    touch_mask = mask;
}

static void touch_read(void)
{
    struct input_event ev[32];
    ssize_t len;
    if (touch_fd < 0)
        return;
    while ((len = read(touch_fd, ev, sizeof ev)) > 0) {
        for (size_t i = 0; i < (size_t)len / sizeof ev[0]; i++) {
            if (ev[i].type == EV_SYN && ev[i].code == SYN_REPORT) {
                touch_report();
            } else if (ev[i].type == EV_ABS) {
                switch (ev[i].code) {
                case ABS_MT_SLOT:
                    cur_slot = ev[i].value >= 0 && ev[i].value < MAX_SLOTS ? ev[i].value : MAX_SLOTS - 1;
                    break;
                case ABS_MT_TRACKING_ID: slot[cur_slot].active = ev[i].value >= 0; break;
                case ABS_MT_POSITION_X:  slot[cur_slot].x = ev[i].value; break;
                case ABS_MT_POSITION_Y:  slot[cur_slot].y = ev[i].value; break;
                }
            }
        }
    }
}

static void keys_open(void)
{
    for (int n = 0; n < 32 && kbd_count < MAX_KEYBOARDS; n++) {
        char path[32];
        unsigned long bits[KEY_MAX / (8 * sizeof(long)) + 1];
        unsigned long abs_bits[ABS_MAX / (8 * sizeof(long)) + 1];
        snprintf(path, sizeof path, "/dev/input/event%d", n);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;
        /* マルチタッチの位置を出すものは、タッチパネルとして使う（最初の 1 つだけ。占有はしない） */
        memset(abs_bits, 0, sizeof abs_bits);
        if (touch_fd < 0 && ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs_bits), abs_bits) >= 0 &&
            has_bit(abs_bits, ABS_MT_POSITION_X) && has_bit(abs_bits, ABS_MT_SLOT) &&
            ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &touch_ax) == 0 &&
            ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &touch_ay) == 0) {
            touch_fd = fd;
            continue;
        }
        memset(bits, 0, sizeof bits);
        /* 文字のキーと Enter を持つものだけをキーボードとして使う（タッチパネルや電源ボタンは除く） */
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) < 0 ||
            !has_bit(bits, KEY_A) || !has_bit(bits, KEY_ENTER)) {
            close(fd);
            continue;
        }
        ioctl(fd, EVIOCGRAB, 1);    /* 占有する。プロセスが終われば自動で外れる */
        kbd_fd[kbd_count++] = fd;
    }
    if (kbd_count == 0)
        fprintf(stderr, "skjar-doom: no keyboard found in /dev/input (run as root?)\n");
}

static unsigned char to_doom_key(int code)
{
    static const char row1[] = "1234567890-=";      /* KEY_1 .. KEY_EQUAL */
    static const char row2[] = "qwertyuiop[]";      /* KEY_Q .. KEY_RIGHTBRACE */
    static const char row3[] = "asdfghjkl;'`";      /* KEY_A .. KEY_GRAVE */
    static const char row4[] = "\\zxcvbnm,./";      /* KEY_BACKSLASH .. KEY_SLASH */

    if (opt_wasd) {
        switch (code) {
        case KEY_W: return DK_UP;
        case KEY_S: return DK_DOWN;
        case KEY_A: return DK_LEFT;
        case KEY_D: return DK_RIGHT;
        case KEY_Q: return DK_STRAFE_L;
        case KEY_E: return DK_STRAFE_R;
        }
    }
    switch (code) {
    case KEY_UP:        return DK_UP;
    case KEY_DOWN:      return DK_DOWN;
    case KEY_LEFT:      return DK_LEFT;
    case KEY_RIGHT:     return DK_RIGHT;
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL: return DK_FIRE;
    case KEY_SPACE:     return DK_USE;
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT: return DK_RSHIFT;      /* 走る */
    case KEY_LEFTALT:
    case KEY_RIGHTALT:  return DK_RALT;         /* 押している間、左右が横移動になる */
    case KEY_ENTER:
    case KEY_KPENTER:   return DK_ENTER;
    case KEY_ESC:       return DK_ESCAPE;
    case KEY_TAB:       return DK_TAB;          /* マップ */
    case KEY_BACKSPACE: return DK_BACKSPACE;
    case KEY_PAUSE:     return DK_PAUSE;
    case KEY_F11:       return DK_F11;
    case KEY_F12:       return DK_F12;
    }
    if (code >= KEY_F1 && code <= KEY_F10)
        return (unsigned char)(DK_F1 + (code - KEY_F1));
    if (code >= KEY_1 && code <= KEY_EQUAL)
        return (unsigned char)row1[code - KEY_1];
    if (code >= KEY_Q && code <= KEY_RIGHTBRACE)
        return (unsigned char)row2[code - KEY_Q];
    if (code >= KEY_A && code <= KEY_GRAVE)
        return (unsigned char)row3[code - KEY_A];
    if (code >= KEY_BACKSLASH && code <= KEY_SLASH)
        return (unsigned char)row4[code - KEY_BACKSLASH];
    return 0;
}

static void keys_read(void)
{
    struct input_event ev[16];
    for (int n = 0; n < kbd_count; n++) {
        ssize_t len;
        while ((len = read(kbd_fd[n], ev, sizeof ev)) > 0) {
            for (size_t i = 0; i < (size_t)len / sizeof ev[0]; i++) {
                if (ev[i].type != EV_KEY || ev[i].value > 1)    /* 2 はキーリピート。使わない */
                    continue;
                queue_push(ev[i].value, to_doom_key(ev[i].code));
            }
        }
    }
    touch_read();
}

/* ---- doomgeneric から呼ばれる関数 ---- */
void DG_Init(void)
{
    screen_open();
    keys_open();
    if (touch_fd < 0)
        btn_w = 0;      /* タッチパネルがなければ、ボタンは出さない */
    for (int n = 0; n < BUTTONS; n++)
        button_draw(n, 0);
}

void DG_DrawFrame(void)
{
    const uint32_t *src = (const uint32_t *)DG_ScreenBuffer;
    const uint32_t *idx = src_index;
    for (int j = 0; j < rect_h; j++) {
        for (int i = 0; i < rect_w; i++)
            line_buf[i] = src[*idx++];
        memcpy(fb_mem + (size_t)(rect_y + j) * fb_stride + (size_t)rect_x * 4, line_buf, (size_t)rect_w * 4);
    }
}

void DG_SleepMs(uint32_t ms)
{
    usleep(ms * 1000);
}

uint32_t DG_GetTicksMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    if (queue_r == queue_w)
        keys_read();
    if (queue_r == queue_w)
        return 0;
    *pressed = queue[queue_r] >> 8;
    *key = queue[queue_r] & 0xff;
    queue_r = (queue_r + 1) % QUEUE_SIZE;
    return 1;
}

void DG_SetWindowTitle(const char *title)
{
    (void)title;
}

/* 音の出し方を、SDL と SDL2_mixer が読む環境変数で渡す。すでに設定されているものは変えない */
static void sound_env(const char *audio_dev)
{
    static const char *const fonts[] = {
        "/usr/share/sounds/sf2/TimGM6mb.sf2",       /* apt の timgm6mb-soundfont（約 6 MB） */
        "/usr/share/sounds/sf2/FluidR3_GM.sf2",     /* apt の fluid-soundfont-gm（約 140 MB） */
        "/usr/share/sounds/sf2/default-GM.sf2",
    };
    setenv("SDL_AUDIODRIVER", "alsa", 0);       /* PulseAudio などを探しに行かせない */
    if (audio_dev)
        setenv("AUDIODEV", audio_dev, 1);       /* SDL の ALSA が読む、出力先の名前 */
    for (size_t i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
        if (access(fonts[i], R_OK) == 0) {
            setenv("SDL_SOUNDFONTS", fonts[i], 0);  /* BGM（MIDI）を鳴らす FluidSynth が使う */
            break;
        }
    }
}

int main(int argc, char **argv)
{
    const char *audio_dev = NULL;
    /* こちらの引数を取り除いて、残りを Doom に渡す */
    int out = 1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "-rotate") == 0 && v) { opt_rotate = atoi(v); i++; }
        else if (strcmp(a, "-fb") == 0 && v) { opt_fb = v; i++; }
        else if (strcmp(a, "-vt") == 0 && v) { opt_vt = strcmp(v, "-") == 0 ? NULL : v; i++; }
        else if (strcmp(a, "-wasd") == 0) { opt_wasd = 1; }
        else if (strcmp(a, "-audio") == 0 && v) { audio_dev = v; i++; }
        else argv[out++] = argv[i];
    }
    sound_env(audio_dev);
    argc = out;
    argv[argc] = NULL;
    if (opt_rotate != 0 && opt_rotate != 90 && opt_rotate != 180 && opt_rotate != 270) {
        fprintf(stderr, "skjar-doom: -rotate must be 0, 90, 180 or 270\n");
        return 1;
    }

    doomgeneric_Create(argc, argv);
    for (;;)
        doomgeneric_Tick();
    return 0;
}
