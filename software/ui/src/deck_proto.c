#include "deck_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERSION     1
#define WINDOW      8
#define QUEUE_LEN   128
#define RESEND_MS   300
#define STALL_MS    1500
#define TIMEOUT_MS  3000
#define PERIOD_MS   1000

typedef char msg_t[DECK_MSG_MAX + 1];

typedef struct {
    msg_t items[QUEUE_LEN];
    int head, count;
} queue_t;

typedef struct {
    msg_t msg;
    uint8_t seq;
    uint32_t first, sent;
} frame_t;

static deck_proto_callbacks_t cb;
static char hello[48];                  /* h の、sid の後ろ */
static bool open_;
static unsigned sid;
static queue_t urgent_queue, normal_queue;
static frame_t window[WINDOW];          /* 送って、まだ受け取られていないもの。古い順 */
static int in_flight;
static uint8_t next_seq, expected;
static bool ack_pending;
static int duplicate_acks;
static uint32_t last_rx, last_ping;
static uint32_t latest;                 /* 渡された時刻のうち、いちばん新しいもの */

/* 受信の途中で読んだ時刻のほうが、その回の tick に渡された時刻より新しいことがある。戻さない（符号なしの
 * 引き算で、ずっと昔に受け取ったことになるのを防ぐ） */
static uint32_t forward(uint32_t now)
{
    if ((int32_t)(now - latest) > 0)
        latest = now;
    return latest;
}

void deck_proto_init(const deck_proto_callbacks_t *callbacks, const char *device, int cols, int rows, int image_px)
{
    cb = *callbacks;
    open_ = false;
    sid = 0;
    latest = 0;
    snprintf(hello, sizeof hello, "%s,%d,%d,%d", device, cols, rows, image_px);
}

bool deck_proto_is_open(void)
{
    return open_;
}

static void clear(void)
{
    urgent_queue.count = normal_queue.count = 0;
    in_flight = 0;
    next_seq = expected = 0;
    ack_pending = false;
    duplicate_acks = 0;
}

static void close_session(void)
{
    bool was = open_;
    open_ = false;
    sid = 0;
    clear();
    if (was)
        cb.closed();
}

static bool push(queue_t *q, const char *msg)
{
    if (q->count == QUEUE_LEN)
        return false;
    snprintf(q->items[(q->head + q->count++) % QUEUE_LEN], sizeof(msg_t), "%s", msg);
    return true;
}

static bool pop(queue_t *q, msg_t out)
{
    if (q->count == 0)
        return false;
    memcpy(out, q->items[q->head], sizeof(msg_t));
    q->head = (q->head + 1) % QUEUE_LEN;
    q->count--;
    return true;
}

static void send_frame(frame_t *f, uint32_t now)
{
    char body[64];
    f->sent = now;
    snprintf(body, sizeof body, "D,%u,%u,%u,%s", sid, f->seq, expected, f->msg);
    ack_pending = false;
    cb.send(body);
}

static void resend(uint32_t now)
{
    for (int i = 0; i < in_flight; i++)
        send_frame(&window[i], now);
}

static void pump(uint32_t now)
{
    while (open_ && in_flight < WINDOW) {
        frame_t *f = &window[in_flight];
        if (!pop(&urgent_queue, f->msg) && !pop(&normal_queue, f->msg))
            break;
        f->seq = next_seq++;
        f->first = now;
        in_flight++;
        send_frame(f, now);
    }
    if (open_ && ack_pending) {
        char body[32];
        ack_pending = false;
        snprintf(body, sizeof body, "A,%u,%u", sid, expected);
        cb.send(body);
    }
}

bool deck_proto_send(const char *msg, bool urgent, uint32_t now)
{
    now = forward(now);
    if (!open_ || strlen(msg) > DECK_MSG_MAX || !push(urgent ? &urgent_queue : &normal_queue, msg))
        return false;
    pump(now);
    return true;
}

static void acked(unsigned ack, bool pure, uint32_t now)
{
    uint8_t base = in_flight ? window[0].seq : next_seq;
    int count = (uint8_t)(ack - base);
    if (count > in_flight)
        return;                         /* 古い ack */
    if (count > 0) {
        in_flight -= count;
        memmove(window, window + count, (size_t)in_flight * sizeof window[0]);
        duplicate_acks = 0;
        /* 残りの待ち時間は、ここから数え直す */
        for (int i = 0; i < in_flight; i++)
            if (now - window[i].sent > RESEND_MS / 2)
                window[i].sent = now - RESEND_MS / 2;
    } else if (pure && in_flight && ++duplicate_acks >= 2) {
        duplicate_acks = 0;
        if (now - window[0].sent > 60)
            resend(now);
    }
}

/* "a,b,c,残り" の数を n 個読み、残りの始まりを返す。読めなければ NULL */
static char *numbers(char *s, unsigned *out, int n)
{
    for (int i = 0; i < n; i++) {
        char *end;
        if (*s < '0' || *s > '9')
            return NULL;
        out[i] = (unsigned)strtoul(s, &end, 10);
        if (*end == ',')
            end++;
        else if (*end != '\0')
            return NULL;
        s = end;
    }
    return s;
}

void deck_proto_receive(const char *body, uint32_t now)
{
    char line[200];
    unsigned n[3];
    if (strlen(body) >= sizeof line || body[0] == '\0' || (body[1] != ',' && body[1] != '\0'))
        return;
    strcpy(line, body);
    now = forward(now);
    char kind = line[0];
    char *rest = line + (line[1] ? 2 : 1);

    if (kind == 'H') {
        if (!numbers(rest, n, 2) || n[1] == 0 || n[1] > 65535)
            return;
        char answer[64];
        snprintf(answer, sizeof answer, "h,%d,%u,%s", VERSION, n[1], hello);
        if (n[0] != VERSION) {
            cb.send(answer);            /* 版が違うことは、ブリッジが知らせる */
            return;
        }
        if (!open_ || sid != n[1]) {
            close_session();
            sid = n[1];
            open_ = true;
            last_ping = now;
            cb.send(answer);            /* opened の中で送るものより先に */
            last_rx = now;
            cb.opened();
        } else {
            cb.send(answer);
        }
        last_rx = now;
        return;
    }
    if (kind != 'P' && kind != 'B' && kind != 'D' && kind != 'A')
        return;
    char *after = numbers(rest, n, kind == 'D' ? 3 : kind == 'A' ? 2 : 1);
    if (!after)
        return;
    if (!open_ || n[0] != sid) {
        if (kind == 'P' || kind == 'D') {
            char unknown[16];
            snprintf(unknown, sizeof unknown, "R,%u", n[0]);
            cb.send(unknown);
        }
        return;
    }
    last_rx = now;
    if (kind == 'B') {
        close_session();
        return;
    }
    if (kind == 'A')
        acked(n[1], true, now);
    if (kind == 'D') {
        acked(n[2], false, now);
        ack_pending = true;             /* 飛んだか、もう受け取ったものでも、次に欲しい番号を知らせる */
        if (n[1] == expected) {
            expected++;
            cb.message(after);
        }
    }
    pump(now);
}

void deck_proto_tick(uint32_t now)
{
    now = forward(now);
    if (!open_)
        return;
    if (now - last_rx >= TIMEOUT_MS || (in_flight && now - window[0].first >= STALL_MS)) {
        close_session();
        return;
    }
    if (in_flight && now - window[0].sent >= RESEND_MS)
        resend(now);
    if (now - last_ping >= PERIOD_MS) {
        char body[16];
        last_ping = now;
        snprintf(body, sizeof body, "P,%u", sid);
        cb.send(body);
    }
    pump(now);
}

void deck_proto_bye(void)
{
    if (open_) {
        char body[16];
        snprintf(body, sizeof body, "B,%u", sid);
        cb.send(body);
    }
    close_session();
}
