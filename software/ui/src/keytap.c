#include "keytap.h"

#include <stdlib.h>

#define SWIPE_START_PX  40      /* 触れた位置からこれだけ動いたら、打つのではなくスワイプ */
#define TAP_HOLD_MS     30      /* 打つとき、押してから離すまでの時間（RP2040 が押したと分かる長さ） */

static keytap_output_t out;

static uint64_t held;                   /* 指が載っていて、まだ打っていないキー（ビット i） */
static uint64_t touched_prev;           /* 前の回に指があったキー */
static uint64_t tapping;                /* 打っている途中（押して、離すのを待っている）キー */
static uint64_t holding;                /* 長押しで押しっぱなしにしているキー（指が離れたら離す） */
static int start_x[KEYTAP_MAX_KEYS], start_y[KEYTAP_MAX_KEYS];
static uint32_t start_ms[KEYTAP_MAX_KEYS];
static uint32_t tap_up_ms[KEYTAP_MAX_KEYS];
static int contacts_prev;

static void set_held(int i, bool on)
{
    uint64_t bit = 1ull << i;
    if (((held & bit) != 0) == on)
        return;
    held = on ? held | bit : held & ~bit;
    if (out.held)
        out.held(i, on, out.user);
}

static void tap_up(int i)
{
    uint64_t bit = 1ull << i;
    if (!(tapping & bit))
        return;
    tapping &= ~bit;
    if (out.key)
        out.key(i, false, out.user);
}

static void hold_up(int i)
{
    uint64_t bit = 1ull << i;
    if (!(holding & bit))
        return;
    holding &= ~bit;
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
        hold_up(i);
    }
    touched_prev = 0;
    contacts_prev = 0;
}

bool keytap_update(const keytap_finger_t *fingers, int count, int contacts, uint32_t now_ms)
{
    /* 打っている途中のキーを、時間が来たら離す */
    for (int i = 0; i < KEYTAP_MAX_KEYS; i++)
        if ((tapping & (1ull << i)) && (int32_t)(now_ms - tap_up_ms[i]) >= 0)
            tap_up(i);

    uint64_t touched = 0;
    bool swipe = false;
    for (int k = 0; k < count; k++) {
        int i = fingers[k].key;
        if (i < 0 || i >= KEYTAP_MAX_KEYS)
            continue;
        uint64_t bit = 1ull << i;
        if (touched & bit)
            continue;       /* 同じキーに 2 本目の指。1 本目だけ見る */
        touched |= bit;
        if (holding & bit)
            continue;       /* 長押し中：指が動いても、離すまで押したまま */
        if (held & bit) {
            if (abs(fingers[k].x - start_x[i]) > SWIPE_START_PX || abs(fingers[k].y - start_y[i]) > SWIPE_START_PX)
                swipe = true;
        } else if (!(touched_prev & bit)) {
            /* 触れはじめ */
            start_x[i] = fingers[k].x;
            start_y[i] = fingers[k].y;
            start_ms[i] = now_ms;
            set_held(i, true);
        }
    }

    /* 長押しのキー：指が離れた（ほかのキーへ滑ったときも）ら離す。スワイプにも、打つのにも数えない */
    for (int i = 0; i < KEYTAP_MAX_KEYS; i++)
        if ((holding & (1ull << i)) && !(touched & (1ull << i)))
            hold_up(i);

    /* 指が消えたキー：指の数が減っていれば離した（打つ）。減っていなければ、指は隣へ滑った */
    uint64_t gone = held & ~touched;
    if (gone && contacts >= contacts_prev)
        swipe = true;
    touched_prev = touched;
    contacts_prev = contacts;

    if (swipe) {
        keytap_reset();
        return true;
    }
    for (int i = 0; i < KEYTAP_MAX_KEYS; i++) {
        uint64_t bit = 1ull << i;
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

    /* 動かさずに KEYTAP_HOLD_MS 載せ続けたキー：ここで押し、指が離れるまで押したままにする
     * （PC のキーリピートや、長押しで別の働きをするキーが使える。あとから指を動かしても Pad へは移らない） */
    for (int i = 0; i < KEYTAP_MAX_KEYS; i++) {
        uint64_t bit = 1ull << i;
        if (!(held & touched & bit) || (int32_t)(now_ms - start_ms[i]) < KEYTAP_HOLD_MS)
            continue;
        set_held(i, false);
        tap_up(i);          /* 直前に叩いたぶんが残っていれば、先に離す */
        holding |= bit;
        if (out.key)
            out.key(i, true, out.user);
    }
    return false;
}
