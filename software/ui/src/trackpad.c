#include "trackpad.h"

#include <math.h>
#include <stddef.h>

#define TAP_MAX_MS        200     /* これより短く触れて離したら「叩いた」 */
#define TAP_MAX_MOVE_PX   12.0f   /* 叩いたとみなす、動きの上限 */
#define DRAG_WINDOW_MS    200     /* 叩いてからこの間に触れて動かすとドラッグ。クリックのボタンを離すのも、この分だけ遅れる */
#define DRAG_START_PX     6.0f
#define SCROLL_STEP_PX    24.0f   /* ホイールの 1 目盛りに当たる指の動き */
#define SCROLL_START_PX   12.0f   /* 2 本指の重心がこれだけ動いたら、スクロールと決める */
#define PINCH_START_PX    20.0f   /* 2 本指の間がこれだけ変わったら、ピンチと決める */
#define PINCH_RATIO       1.5f    /* ピンチは、間の変化が重心の動きのこの倍以上（片方の指だけ動かすと 2 倍になる） */
#define PINCH_STEP_PX     40.0f   /* ズームのホイール 1 目盛りに当たる、間の変化 */
#define GAIN_BASE         1.2f    /* カーソルの速さ（指の px に対する倍率） */
#define GAIN_ACCEL        0.06f   /* 速く動かすほど遠くへ（1 回の動き 1 px ごとに足す倍率） */
#define GAIN_MAX          3.0f
#define JUMP_PX           100.0f  /* 1 回でこれより大きく動いたら、指の動きではなく位置の飛びとみなす */

static trackpad_output_t out;

static int prev_count;
static float prev_x, prev_y;
static uint32_t touch_start_ms;
static int max_count;           /* この触れ方で、いちばん多かった指の数 */
static float moved;             /* この触れ方で動いた距離 */
static uint32_t last_tap_ms;
/* 1 本指で叩いたあと、DRAG_WINDOW_MS の間は左ボタンを押したままにする。すぐ触れて動かしたら、そのまま
 * ドラッグにつなげる（いったん離すと、ドラッグの押しと合わせて、PC にはダブルクリックに見える） */
static bool tap_held;
static bool drag_candidate;     /* 叩いた直後に触れた */
static bool dragging;
static uint8_t side_buttons;
static float acc_x, acc_y;      /* カーソルの端数 */
static float acc_v, acc_h;      /* スクロールの端数 */
/* 2 本指の動きが、スクロールかピンチか。決めたら、指の数が変わるまで変えない */
static enum { TWO_UNDECIDED, TWO_SCROLL, TWO_PINCH } two_mode;
static float two_x, two_y, two_spread;  /* 見分けはじめたときの重心と間 */
static float prev_spread;
static float acc_zoom;          /* ズームの端数 */
static bool strip_touching;     /* スクロールの帯 */
static float strip_prev_y, strip_acc;
static bool continue_swipe;     /* 次の触れはじめは、叩いたとみなさない */

static uint8_t buttons_now(void)
{
    return (uint8_t)(side_buttons | (dragging || tap_held ? TRACKPAD_BTN_LEFT : 0));
}

static int clamp127(int v)
{
    return v < -127 ? -127 : v > 127 ? 127 : v;
}

static void send_pointer(int dx, int dy)
{
    if (!out.pointer)
        return;
    /* 大きな動きは −127〜127 に分けて送る */
    do {
        int sx = clamp127(dx), sy = clamp127(dy);
        out.pointer(sx, sy, buttons_now(), out.user);
        dx -= sx;
        dy -= sy;
    } while (dx != 0 || dy != 0);
}

static void send_buttons(void)
{
    if (out.pointer)
        out.pointer(0, 0, buttons_now(), out.user);
}

static void release_tap(void)
{
    if (!tap_held)
        return;
    tap_held = false;
    send_buttons();
}

static void click(uint8_t button)
{
    if (!out.pointer)
        return;
    out.pointer(0, 0, (uint8_t)(buttons_now() | button), out.user);
    out.pointer(0, 0, buttons_now(), out.user);
}

/* 2 本指の動きを見分けるところからやり直す。ピンチの途中なら Ctrl を離す */
static void two_begin(const trackpad_frame_t *f)
{
    if (two_mode == TWO_PINCH)
        out.zoom_key(false, out.user);
    two_mode = TWO_UNDECIDED;
    acc_zoom = 0;
    two_x = f ? f->x : 0;
    two_y = f ? f->y : 0;
    two_spread = f ? f->spread : 0;
}

void trackpad_init(const trackpad_output_t *o)
{
    if (o)
        out = *o;
    trackpad_reset();
}

void trackpad_reset(void)
{
    bool had_buttons = buttons_now() != 0;
    two_begin(NULL);
    prev_count = 0;
    max_count = 0;
    moved = 0;
    tap_held = false;
    drag_candidate = false;
    dragging = false;
    side_buttons = 0;
    acc_x = acc_y = acc_v = acc_h = 0;
    strip_touching = false;
    strip_acc = 0;
    continue_swipe = false;
    if (had_buttons)
        send_buttons();
}

void trackpad_continue_swipe(void)
{
    continue_swipe = true;
}

void trackpad_strip_update(bool touching, float y)
{
    if (!touching) {
        strip_touching = false;
        strip_acc = 0;
        return;
    }
    if (strip_touching) {
        float dy = y - strip_prev_y;
        if (fabsf(dy) <= JUMP_PX) {
            strip_acc += dy / SCROLL_STEP_PX;
            int iv = (int)strip_acc;
            strip_acc -= (float)iv;
            if (iv != 0 && out.wheel)
                out.wheel(clamp127(iv), 0, out.user);
        }
    }
    strip_touching = true;
    strip_prev_y = y;
}

void trackpad_set_side_buttons(uint8_t buttons)
{
    if (buttons == side_buttons)
        return;
    side_buttons = buttons;
    send_buttons();
}

static void move_pointer(float dx, float dy)
{
    float speed = sqrtf(dx * dx + dy * dy);
    float gain = GAIN_BASE + GAIN_ACCEL * speed;
    if (gain > GAIN_MAX)
        gain = GAIN_MAX;
    acc_x += dx * gain;
    acc_y += dy * gain;
    int ix = (int)acc_x, iy = (int)acc_y;   /* 0 に向けて切り捨て、端数は次に回す */
    acc_x -= (float)ix;
    acc_y -= (float)iy;
    if (ix != 0 || iy != 0)
        send_pointer(ix, iy);
}

static void scroll(float dx, float dy)
{
    /* 指と同じ向きに中身が動く（指を下へ → 中身が下へ → 上へスクロール） */
    acc_v += dy / SCROLL_STEP_PX;
    acc_h += -dx / SCROLL_STEP_PX;
    int iv = (int)acc_v, ih = (int)acc_h;
    acc_v -= (float)iv;
    acc_h -= (float)ih;
    if ((iv != 0 || ih != 0) && out.wheel)
        out.wheel(clamp127(iv), clamp127(ih), out.user);
}

/* 2 本指の動き：重心が動けばスクロール、間が変わればピンチ */
static void two_fingers(const trackpad_frame_t *f)
{
    if (two_mode == TWO_UNDECIDED) {
        float dx = f->x - two_x, dy = f->y - two_y;
        float center = sqrtf(dx * dx + dy * dy);
        float spread = fabsf(f->spread - two_spread);
        bool pinching = out.zoom_key && spread >= center * PINCH_RATIO;
        if (pinching && spread >= PINCH_START_PX) {
            two_mode = TWO_PINCH;
            moved = TAP_MAX_MOVE_PX + 1.0f;     /* すばやいピンチを、2 本指で叩いたとみなさない */
            acc_zoom = (f->spread - two_spread) / PINCH_STEP_PX;
            /* Ctrl だけ先に送り、ホイールは次の回から。キーボードとマウスは USB の別の口なので、
             * 同時に出すと PC がホイールを先に読み、ズームでなくスクロールになることがある */
            out.zoom_key(true, out.user);
        } else if (!pinching && center >= SCROLL_START_PX) {
            two_mode = TWO_SCROLL;
            scroll(dx, dy);     /* 見分ける間に動いた分も入れる */
        }
    } else if (two_mode == TWO_SCROLL) {
        scroll(f->x - prev_x, f->y - prev_y);
    } else {
        acc_zoom += (f->spread - prev_spread) / PINCH_STEP_PX;
        int iv = (int)acc_zoom;
        acc_zoom -= (float)iv;
        if (iv != 0 && out.wheel)
            out.wheel(clamp127(iv), 0, out.user);
    }
}

static void touch_ended(uint32_t now_ms)
{
    uint32_t duration = now_ms - touch_start_ms;
    bool tap = duration <= TAP_MAX_MS && moved <= TAP_MAX_MOVE_PX;

    /* 前に叩いた分のボタンか、ドラッグのボタンを離す */
    if (dragging || tap_held) {
        dragging = false;
        tap_held = false;
        send_buttons();
    }
    if (tap) {
        if (max_count >= 3) {
            click(TRACKPAD_BTN_MIDDLE);
        } else if (max_count == 2) {
            click(TRACKPAD_BTN_RIGHT);
        } else {
            /* 押すだけ。離すのは、DRAG_WINDOW_MS たってから（trackpad_update）か、次に離れたとき。
             * 続けて 2 回叩けば、ここを 2 回通ってダブルクリックになる */
            tap_held = true;
            last_tap_ms = now_ms;
            send_buttons();
        }
    }
    drag_candidate = false;
    acc_x = acc_y = acc_v = acc_h = 0;
}

void trackpad_update(const trackpad_frame_t *f, uint32_t now_ms)
{
    int n = f->count;

    if (n == 0) {
        if (prev_count > 0) {
            two_begin(NULL);
            touch_ended(now_ms);
        } else if (tap_held && now_ms - last_tap_ms > DRAG_WINDOW_MS) {
            release_tap();
        }
        prev_count = 0;
        return;
    }

    if (prev_count == 0) {
        /* 触れはじめ */
        touch_start_ms = now_ms;
        max_count = n;
        moved = continue_swipe ? TAP_MAX_MOVE_PX + 1.0f : 0;
        continue_swipe = false;
        if (n >= 2 || now_ms - last_tap_ms > DRAG_WINDOW_MS)
            release_tap();
        drag_candidate = tap_held;
        two_begin(f);
    } else if (n != prev_count) {
        /* 指が増えた・減った。重心が飛ぶので、この回は動かさない */
        if (n > max_count)
            max_count = n;
        if (n >= 2)
            release_tap();
        two_begin(f);
    } else if (fabsf(f->x - prev_x) > JUMP_PX || fabsf(f->y - prev_y) > JUMP_PX ||
               (n == 2 && fabsf(f->spread - prev_spread) > JUMP_PX)) {
        /* 触れた直後の古い位置や、ノイズ。動きには数えず、基準だけ置き直す */
        if (two_mode == TWO_UNDECIDED)
            two_begin(f);
    } else {
        float dx = f->x - prev_x, dy = f->y - prev_y;
        moved += fabsf(dx) + fabsf(dy);
        if (max_count >= 2) {
            /* 2 本指以上で触れたら、指が 1 本に減ってもカーソルは動かさない */
            if (n == 2 && max_count == 2)
                two_fingers(f);
            else if (n >= 2)
                scroll(dx, dy);
        } else {
            if (drag_candidate && !dragging && moved >= DRAG_START_PX) {
                /* ボタンは、叩いたときから押したまま */
                dragging = true;
                tap_held = false;
            }
            move_pointer(dx, dy);
        }
    }

    prev_count = n;
    prev_x = f->x;
    prev_y = f->y;
    prev_spread = f->spread;
}
