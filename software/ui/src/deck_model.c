#include "deck_model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "deck_proto.h"
#include "wifi_fetch.h"

#define WANTS_MAX      160
#define WIFI_PAUSE_MS  30000    /* Wi-Fi でだめだったら、この間は USB だけを使う */
#define WIFI_CHECK_MS  5000

typedef enum {
    WANT_IDLE = 0,              /* いまは頼んでいない（受け取りかけの中身は残っている） */
    WANT_ASK,                   /* N を送る（列がいっぱいなら、次の poll で） */
    WANT_USB,                   /* N を送った */
    WANT_WIFI,                  /* Wi-Fi で取る番を待つ */
    WANT_WIFI_NOW,              /* Wi-Fi で取っている */
} want_state_t;

/* 足りない画像 */
typedef struct {
    bool used;
    uint8_t id[DECK_ID_LEN];
    want_state_t state;
    bool persist;               /* SD カードに残す */
    uint8_t *data;
    size_t len, have;
    uint32_t touched;
} want_t;

static deck_model_callbacks_t cb;
static int keys;
static deck_button_t buttons[DECK_KEYS_MAX];
static bool down[DECK_KEYS_MAX];        /* E,1 を送った */
static deck_status_t status;
static want_t wants[WANTS_MAX];
static int refs[256];                   /* I の番号 → wants の番号。-1 なら知らない */
static uint32_t now, touch_counter;
static const char *fixed_address;
static char address[24];                /* ブリッジに知らせた Wi-Fi のアドレス */
static uint32_t address_checked;
static bool wifi_offered, wifi_paused;
static uint32_t wifi_paused_at;
static bool status_changed;

/* ---- base64url ---- */

static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

int deck_base64_decode(const char *in, uint8_t *out, int max)
{
    uint32_t bits = 0;
    int count = 0, n = 0;
    for (; *in; in++) {
        const char *p = strchr(alphabet, *in);
        if (!p)
            return -1;
        bits = bits << 6 | (uint32_t)(p - alphabet);
        count += 6;
        if (count >= 8) {
            if (n == max)
                return -1;
            count -= 8;
            out[n++] = (uint8_t)(bits >> count);
        }
    }
    return n;
}

void deck_id_encode(const uint8_t id[DECK_ID_LEN], char out[23])
{
    uint32_t bits = 0;
    int count = 0, n = 0;
    for (int i = 0; i < DECK_ID_LEN; i++) {
        bits = bits << 8 | id[i];
        for (count += 8; count >= 6; count -= 6)
            out[n++] = alphabet[(bits >> (count - 6)) & 63];
    }
    out[n++] = alphabet[(bits << (6 - count)) & 63];
    out[n] = '\0';
}

static bool read_id(const char *s, uint8_t id[DECK_ID_LEN])
{
    return strlen(s) == 22 && deck_base64_decode(s, id, DECK_ID_LEN) == DECK_ID_LEN;
}

static bool read_number(const char *s, long max, long *out)
{
    char *end;
    if (*s < '0' || *s > '9')
        return false;
    *out = strtol(s, &end, 10);
    return *end == '\0' && *out <= max;
}

/* s を , で n 個までに分ける。最後のものには残り全部が入る */
static int split(char *s, char **f, int max)
{
    int n = 0;
    while (n < max) {
        f[n++] = s;
        char *comma = n < max ? strchr(s, ',') : NULL;
        if (!comma)
            break;
        *comma = '\0';
        s = comma + 1;
    }
    return n;
}

static void say(const char *kind, const uint8_t id[DECK_ID_LEN])
{
    char text[23], msg[DECK_MSG_MAX + 1];
    deck_id_encode(id, text);
    snprintf(msg, sizeof msg, "%s,%s", kind, text);
    deck_proto_send(msg, false, now);
}

/* ---- 足りない画像 ---- */

static want_t *find_want(const uint8_t id[DECK_ID_LEN])
{
    for (int i = 0; i < WANTS_MAX; i++)
        if (wants[i].used && memcmp(wants[i].id, id, DECK_ID_LEN) == 0)
            return &wants[i];
    return NULL;
}

static void drop_want(want_t *w)
{
    for (int i = 0; i < 256; i++)
        if (refs[i] == (int)(w - wants))
            refs[i] = -1;
    free(w->data);
    memset(w, 0, sizeof *w);
}

static want_t *new_want(const uint8_t id[DECK_ID_LEN])
{
    want_t *slot = NULL;
    for (int i = 0; i < WANTS_MAX; i++) {
        want_t *w = &wants[i];
        if (!w->used) {
            slot = w;
            break;
        }
        if (w->state != WANT_WIFI_NOW && (!slot || w->touched < slot->touched))
            slot = w;               /* 空きがなければ、いちばん古いものをあきらめる */
    }
    if (slot->used)
        drop_want(slot);
    slot->used = true;
    memcpy(slot->id, id, DECK_ID_LEN);
    return slot;
}

static bool wifi_usable(void)
{
    return wifi_offered && !wifi_paused;
}

/* N を送る。始まりは、もう持っている長さ */
static void ask(want_t *w)
{
    char text[23], msg[DECK_MSG_MAX + 1];
    deck_id_encode(w->id, text);
    snprintf(msg, sizeof msg, "N,%s,%u", text, (unsigned)w->have);
    w->state = deck_proto_send(msg, false, now) ? WANT_USB : WANT_ASK;
}

static void need(const uint8_t id[DECK_ID_LEN], bool persist)
{
    want_t *w = find_want(id);
    if (!w)
        w = new_want(id);
    w->persist |= persist;
    w->touched = ++touch_counter;
    if (w->state != WANT_IDLE)
        return;                     /* もう頼んでいる */
    if (wifi_usable())
        w->state = WANT_WIFI;
    else
        ask(w);
}

static void count_waiting(void)
{
    int n = 0;
    for (int i = 0; i < keys; i++)
        n += buttons[i].has_image && !buttons[i].blob;
    if (n != status.waiting) {
        status.waiting = n;
        status_changed = true;
    }
}

/* 画像が届いた。data はもらい受ける */
static void arrived(want_t *w, uint8_t *data, size_t len)
{
    uint8_t id[DECK_ID_LEN];
    memcpy(id, w->id, sizeof id);
    if (!deck_cache_put(id, data, len, w->persist)) {
        fprintf(stderr, "deck: an image arrived damaged, asking again\n");
        w->have = 0;
        ask(w);
        return;
    }
    drop_want(w);
    for (int i = 0; i < keys; i++) {
        deck_button_t *b = &buttons[i];
        if (b->has_image && !b->blob && memcmp(b->image, id, DECK_ID_LEN) == 0) {
            b->blob = deck_cache_get(id);
            cb.button(i);
        }
    }
    say("Y", id);
    count_waiting();
}

/* ---- Wi-Fi ---- */

static void wifi_to_usb(void)
{
    for (int i = 0; i < WANTS_MAX; i++)
        if (wants[i].used && (wants[i].state == WANT_WIFI || wants[i].state == WANT_WIFI_NOW))
            ask(&wants[i]);
}

static void update_wifi_status(void)
{
    if (status.wifi != wifi_usable()) {
        status.wifi = wifi_usable();
        status_changed = true;
    }
}

static void fetched(wifi_fetch_result_t result, uint8_t *data, size_t len)
{
    want_t *w = NULL;
    for (int i = 0; i < WANTS_MAX; i++)
        if (wants[i].used && wants[i].state == WANT_WIFI_NOW)
            w = &wants[i];
    if (result == WIFI_FETCH_FAILED) {
        fprintf(stderr, "deck: Wi-Fi does not work, using USB for a while\n");
        wifi_paused = true;
        wifi_paused_at = now;
        wifi_to_usb();
        update_wifi_status();
    } else if (!w) {
        free(data);
    } else if (result == WIFI_FETCH_MISSING) {
        ask(w);
    } else {
        arrived(w, data, len);
    }
}

/* 次に Wi-Fi で取るもの：出ているボタンのもの（左上から）、ほかの古い順 */
static want_t *next_wifi(void)
{
    for (int i = 0; i < keys; i++) {
        want_t *w = buttons[i].has_image && !buttons[i].blob ? find_want(buttons[i].image) : NULL;
        if (w && w->state == WANT_WIFI)
            return w;
    }
    want_t *oldest = NULL;
    for (int i = 0; i < WANTS_MAX; i++)
        if (wants[i].used && wants[i].state == WANT_WIFI && (!oldest || wants[i].touched < oldest->touched))
            oldest = &wants[i];
    return oldest;
}

static void poll_wifi(void)
{
    if (wifi_paused && now - wifi_paused_at >= WIFI_PAUSE_MS) {
        wifi_paused = false;
        update_wifi_status();
    }
    /* 1 回の poll で、すぐ返ってくるぶんは続けて取る（家の中の LAN なら 1 枚数 ms）。画面を止めないよう 8 枚まで */
    for (int i = 0; i < 8; i++) {
        want_t *w;
        if (!wifi_fetch_busy() && wifi_usable() && (w = next_wifi()) != NULL) {
            char id[23];
            deck_id_encode(w->id, id);
            w->state = WANT_WIFI_NOW;
            wifi_fetch_start(id, DECK_IMAGE_MAX, fetched, now);
        }
        if (!wifi_fetch_busy())
            break;
        wifi_fetch_poll(now);
        if (wifi_fetch_busy())
            break;
    }

    if (deck_proto_is_open() && now - address_checked >= WIFI_CHECK_MS) {
        char current[24], msg[DECK_MSG_MAX + 1];
        address_checked = now;
        if (fixed_address)
            snprintf(current, sizeof current, "%s", fixed_address);
        else
            wifi_fetch_address(current, sizeof current);
        if (strcmp(current, address) != 0) {
            snprintf(msg, sizeof msg, current[0] ? "V,%s" : "V", current);
            if (deck_proto_send(msg, false, now))
                strcpy(address, current);
        }
    }
}

static void wifi_offer(char **f, int n)
{
    uint8_t key[32];
    long port;
    int key_len;
    wifi_fetch_clear();
    wifi_offered = n == 4 && read_number(f[2], 65535, &port) && (key_len = deck_base64_decode(f[3], key, sizeof key)) > 0
                   && wifi_fetch_set(f[1], (int)port, key, (size_t)key_len);
    wifi_paused = false;
    if (!wifi_offered)
        wifi_to_usb();
    else
        for (int i = 0; i < WANTS_MAX; i++)         /* USB で頼んだものも Wi-Fi で取る。揃えば、Y で USB の分は止まる */
            if (wants[i].used && wants[i].state != WANT_IDLE)
                wants[i].state = WANT_WIFI;
    update_wifi_status();
}

/* ---- ボタン ---- */

static void clear_button(int key)
{
    deck_button_t *b = &buttons[key];
    deck_blob_t *old = b->blob;
    memset(b, 0, sizeof *b);
    b->fg = 0xFFFFFF;
    cb.button(key);
    deck_cache_release(old);
}

static void set_button(int key, long flags, uint32_t bg, uint32_t fg, const char *image)
{
    deck_button_t *b = &buttons[key];
    uint8_t id[DECK_ID_LEN];
    bool has = read_id(image, id);
    bool same = has == b->has_image && (!has || memcmp(id, b->image, DECK_ID_LEN) == 0);
    deck_blob_t *old = NULL;

    b->pressed = flags & 1;
    b->dynamic = flags & 2;
    b->bg = bg;
    b->fg = fg;
    if (!same) {
        old = b->blob;
        b->text[0] = '\0';
        b->has_image = has;
        if (has)
            memcpy(b->image, id, DECK_ID_LEN);
        b->blob = has ? deck_cache_get(id) : NULL;
    }
    cb.button(key);
    deck_cache_release(old);
    if (has && !b->blob)
        need(id, !b->dynamic);
    count_waiting();
}

static void set_text(char **f)
{
    /* 分かれて届く字は、そろってから出す */
    static uint8_t part[DECK_TEXT_MAX];
    static int part_key = -1, part_len, part_next;
    long key, index, count;
    if (!read_number(f[1], keys - 1, &key) || !read_number(f[2], 99, &index) || !read_number(f[3], 99, &count))
        return;
    if (index == 0) {
        part_key = (int)key;
        part_len = part_next = 0;
    }
    if (part_key != key || part_next != index)
        return;
    int n = deck_base64_decode(f[4], part + part_len, DECK_TEXT_MAX - part_len);
    if (n < 0) {
        part_key = -1;
        return;
    }
    part_len += n;
    part_next++;
    if (part_next < count)
        return;
    memcpy(buttons[key].text, part, (size_t)part_len);
    buttons[key].text[part_len] = '\0';
    part_key = -1;
    cb.button((int)key);
}

/* ---- 届いたもの ---- */

static void query(const uint8_t id[DECK_ID_LEN], long flags)
{
    if (deck_cache_has(id))
        say("Y", id);
    else
        need(id, !(flags & 2));
}

static void image_start(long ref, const uint8_t id[DECK_ID_LEN], long len, long offset)
{
    want_t *w = find_want(id);
    refs[ref] = -1;
    if (!w || len < 1)
        return;                     /* もう要らない（Wi-Fi で先に届いた） */
    if (w->len != (size_t)len) {
        free(w->data);
        w->data = malloc((size_t)len);
        w->len = w->data ? (size_t)len : 0;
        w->have = 0;
        if (!w->data)
            return;
    }
    refs[ref] = (int)(w - wants);
    if ((size_t)offset > w->have)
        ask(w);                     /* 頼んだところより後ろから来た */
}

static void image_chunk(long ref, long offset, const char *text)
{
    uint8_t data[160];
    want_t *w = refs[ref] >= 0 ? &wants[refs[ref]] : NULL;
    int n = deck_base64_decode(text, data, sizeof data);
    if (!w || !w->data || w->state == WANT_WIFI_NOW || n <= 0)
        return;
    if ((size_t)offset > w->have) {
        refs[ref] = -1;             /* 間が空いている。続きを頼み直す */
        ask(w);
        return;
    }
    size_t skip = w->have - (size_t)offset;
    if (skip >= (size_t)n || w->have + (size_t)n - skip > w->len)
        return;                     /* もう持っている */
    memcpy(w->data + w->have, data + skip, (size_t)n - skip);
    w->have += (size_t)n - skip;
    if (w->have == w->len) {
        uint8_t *whole = w->data;
        size_t len = w->len;
        w->data = NULL;
        w->len = 0;
        arrived(w, whole, len);
    }
}

static void on_message(char *msg)
{
    char *f[6];
    long a, b, c;
    uint8_t id[DECK_ID_LEN];
    int n = split(msg, f, 6);
    if (strlen(f[0]) != 1)
        return;
    switch (f[0][0]) {
    case 'S':
        if (n >= 4 && read_number(f[1], 2, &a) && read_number(f[2], 9999, &b) && read_number(f[3], 255, &c)) {
            status.link = a == 1 ? DECK_READY : a == 2 ? DECK_PENDING : DECK_NO_COMPANION;
            status.page = (int)b;
            status.can_change_page = c & 1;
            if (status.link != DECK_READY)
                memset(down, 0, sizeof down);
            status_changed = true;
        }
        break;
    case 'K':
        if (n == 6 && read_number(f[1], keys - 1, &a) && read_number(f[2], 255, &b))
            set_button((int)a, b, (uint32_t)strtoul(f[3], NULL, 16) & 0xFFFFFF, (uint32_t)strtoul(f[4], NULL, 16) & 0xFFFFFF,
                       f[5]);
        break;
    case 'T':
        if (n == 5)
            set_text(f);
        break;
    case 'X':
        for (int i = 0; i < keys; i++)
            clear_button(i);
        count_waiting();
        break;
    case 'Q':
        if (n >= 3 && read_id(f[1], id) && read_number(f[2], 255, &a))
            query(id, a);
        break;
    case 'I':
        if (n >= 5 && read_number(f[1], 255, &a) && read_id(f[2], id) && read_number(f[3], DECK_IMAGE_MAX, &b)
            && read_number(f[4], DECK_IMAGE_MAX, &c))
            image_start(a, id, b, c);
        break;
    case 'C':
        if (n == 4 && read_number(f[1], 255, &a) && read_number(f[2], DECK_IMAGE_MAX, &b))
            image_chunk(a, b, f[3]);
        break;
    case 'U':
        if (n == 2 && read_id(f[1], id)) {
            want_t *w = find_want(id);
            if (w)
                drop_want(w);
        }
        break;
    case 'W':
        wifi_offer(f, n);
        break;
    case 'O':
        if (n >= 3 && read_number(f[1], 9999, &a) && read_number(f[2], 9999, &b)) {
            status.sync_done = (int)a;
            status.sync_total = (int)b;
            status_changed = true;
        }
        break;
    default:
        break;
    }
}

/* ---- セッション ---- */

static void stop_requests(void)
{
    memset(down, 0, sizeof down);
    for (int i = 0; i < 256; i++)
        refs[i] = -1;
    for (int i = 0; i < WANTS_MAX; i++)
        wants[i].state = WANT_IDLE;     /* 受け取りかけの中身は残し、次のセッションで続きから */
    wifi_fetch_clear();
    wifi_offered = wifi_paused = false;
    address[0] = '\0';
    address_checked = now - WIFI_CHECK_MS;
    status = (deck_status_t){ 0 };
    status_changed = true;
}

static void on_opened(void)
{
    stop_requests();
    status.link = DECK_NO_COMPANION;
    for (int i = 0; i < keys; i++)
        clear_button(i);
}

/* 切れたら、ボタンは出したまま、押せなくする（画面が暗くする） */
static void on_closed(void)
{
    int page = status.page;
    stop_requests();
    status.page = page;
}

/* ---- 外から ---- */

void deck_model_init(int cols, int rows, int image_px, const char *device, void (*send)(const char *body),
                     const char *wifi_address, const deck_model_callbacks_t *callbacks)
{
    const deck_proto_callbacks_t proto = { .send = send, .opened = on_opened, .closed = on_closed, .message = on_message };
    cb = *callbacks;
    keys = cols * rows;
    fixed_address = wifi_address;
    memset(buttons, 0, sizeof buttons);
    for (int i = 0; i < keys; i++)
        buttons[i].fg = 0xFFFFFF;
    deck_proto_init(&proto, device, cols, rows, image_px);
    stop_requests();
}

void deck_model_deinit(void)
{
    deck_proto_bye();
    wifi_fetch_clear();
    for (int i = 0; i < WANTS_MAX; i++)
        if (wants[i].used)
            drop_want(&wants[i]);
    for (int i = 0; i < keys; i++) {
        deck_cache_release(buttons[i].blob);
        buttons[i].blob = NULL;
    }
}

void deck_model_receive(const char *body, uint32_t now_ms)
{
    now = now_ms;
    deck_proto_receive(body, now);
}

void deck_model_poll(uint32_t now_ms)
{
    now = now_ms;
    deck_proto_tick(now);
    if (deck_proto_is_open())
        for (int i = 0; i < WANTS_MAX; i++)
            if (wants[i].used && wants[i].state == WANT_ASK)
                ask(&wants[i]);
    poll_wifi();
    if (status_changed) {
        status_changed = false;
        cb.status();
    }
}

const deck_button_t *deck_model_button(int key)
{
    return &buttons[key];
}

const deck_status_t *deck_model_status(void)
{
    return &status;
}

bool deck_model_press(int key, bool pressed)
{
    char msg[16];
    /* 離すのは、押したことを送ったものだけ（切れている間に触り始めた指を、つながってから効かせない） */
    if (key < 0 || key >= keys || status.link != DECK_READY || down[key] == pressed)
        return false;
    snprintf(msg, sizeof msg, "E,%d,%d", key, pressed ? 1 : 0);
    if (!deck_proto_send(msg, true, now))
        return false;
    down[key] = pressed;
    return true;
}

bool deck_model_change_page(bool forward)
{
    return status.link == DECK_READY && status.can_change_page && deck_proto_send(forward ? "G,1" : "G,0", true, now);
}

bool deck_model_sync_all(void)
{
    return status.link == DECK_READY && deck_proto_send("M", true, now);
}
