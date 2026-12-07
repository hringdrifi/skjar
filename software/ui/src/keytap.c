#include "keytap.h"

#include <stdlib.h>

#define SWIPE_START_PX  40      /* 触れた位置からこれだけ動いたら、打つのではなくスワイプ */
#define TAP_HOLD_MS     30      /* 打つとき、押してから離すまでの時間（RP2040 が押したと分かる長さ） */

static keytap_output_t out;

static uint32_t held;                   /* 指が載っていて、まだ打っていないキー（ビット i） */
static uint32_t touched_prev;           /* 前の回に指があったキー */
static uint32_t tapping;                /* 打っている途中（押して、離すのを待っている）キー */
static int start_x[KEYTAP_MAX_KEYS], start_y[KEYTAP_MAX_KEYS];
static uint32_t tap_up_ms[KEYTAP_MAX_KEYS];
static int contacts_prev;

static void set_held(int i, bool on)
{
    uint32_t bit = 1u << i;
    if (((held & bit) != 0) == on)
        return;
    held = on ? held | bit : held & ~bit;
    if (out.held)
        out.held(i, on, out.user);
}

static void tap_up(int i)
{
    uint32_t bit = 1u << i;
    if (!(tapping & bit))
        return;
    tapping &= ~bit;
    if (out.key)
        out.key(i, false, out.user);
}

void keytap_init(const keytap_output_t *o)
{
    if (o)
        out = *o;
    keytap_reset();
}

void keytap_reset(void)
{
    for (int i = 0; i < KEYTAP_MAX_KEYS; i++) {
        set_held(i, false);
        tap_up(i);
    }
    touched_prev = 0;
    contacts_prev = 0;
}

bool keytap_update(const keytap_finger_t *fingers, int count, int contacts, uint32_t now_ms)
{
    /* 打っている途中のキーを、時間が来たら離す */
    for (int i = 0; i < KEYTAP_MAX_KEYS; i++)
        if ((tapping & (1u << i)) && (int32_t)(now_ms - tap_up_ms[i]) >= 0)
            tap_up(i);

    uint32_t touched = 0;
    bool swipe = false;
    for (int k = 0; k < count; k++) {
        int i = fingers[k].key;
        if (i < 0 || i >= KEYTAP_MAX_KEYS)
            continue;
        uint32_t bit = 1u << i;
        if (touched & bit)
            continue;       /* 同じキーに 2 本目の指。1 本目だけ見る */
        touched |= bit;
        if (held & bit) {
            if (abs(fingers[k].x - start_x[i]) > SWIPE_START_PX || abs(fingers[k].y - start_y[i]) > SWIPE_START_PX)
                swipe = true;
        } else if (!(touched_prev & bit)) {
            /* 触れはじめ */
            start_x[i] = fingers[k].x;
            start_y[i] = fingers[k].y;
            set_held(i, true);
        }
    }

    /* 指が消えたキー：指の数が減っていれば離した（打つ）。減っていなければ、指は隣へ滑った */
    uint32_t gone = held & ~touched;
    if (gone && contacts >= contacts_prev)
        swipe = true;
    touched_prev = touched;
    contacts_prev = contacts;

    if (swipe) {
        keytap_reset();
        return true;
    }
    for (int i = 0; i < KEYTAP_MAX_KEYS; i++) {
        uint32_t bit = 1u << i;
        if (!(gone & bit))
            continue;
        set_held(i, false);
        if (tapping & bit)
            tap_up(i);      /* 続けて叩いた。前のぶんを離してから押し直す */
        tapping |= bit;
        tap_up_ms[i] = now_ms + TAP_HOLD_MS;
        if (out.key)
            out.key(i, true, out.user);
    }
    return false;
}
