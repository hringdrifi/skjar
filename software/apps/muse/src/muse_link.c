#include "muse_link.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "muse_proc.h"
#include "muse_view.h"
#include "pcm.h"
#include "voice.h"

#define RESTART_MS  5000
#define SPOKEN      "（声で話しました）"     /* 文字が届くまでの、仮の依頼 */
#define ROW_MAX    (512 * 1024)    /* 1 行の上限。答えは 64 KB まで（SDK）なので、足りる */

static const char *bridge;
static bool running, online, working;
static bool side;                   /* サイドチャットにいる */
static bool want_past;              /* 開く前の会話を受ける。橋渡しを起動し直したときは、もう出してあるので受けない */
static enum { PAST_NONE, PAST_MORE, PAST_READING } past;
static uint32_t past_failed_ms;
static uint32_t stopped_ms;
static char *line;
static size_t line_len, line_cap;
static bool line_skip;              /* 長すぎる行を、次の改行まで捨てている */

static void start(void)
{
    line_len = 0;
    line_skip = false;
    if (side) {                     /* 橋渡しは、いつもメインから始まる */
        side = false;
        muse_view_chat(0);
    }
    want_past = road_count() == 0;
    past = PAST_NONE;
    muse_view_older(OLDER_IDLE);
    running = muse_proc_start(bridge);
    stopped_ms = lv_tick_get();
}

void muse_link_open(const char *command)
{
    bridge = command;
    muse_view_online(false, "Muse につないでいます");
    start();
}

void muse_link_close(void)
{
    muse_proc_stop();
    running = online = working = false;
    free(line);
    line = NULL;
    line_len = line_cap = 0;
}

/* \n、\t、\\ を元に戻す（その場で縮める） */
static void unescape(char *s)
{
    char *out = s;
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            *out++ = *s == 'n' ? '\n' : *s == 't' ? '\t' : *s;
        } else {
            *out++ = *s;
        }
    }
    *out = '\0';
}

static void end_turn(road_state_t state, const char *text)
{
    if (!working)
        return;
    working = false;
    muse_view_turn_end(state, text);
}

static void handle(char *s)
{
    char *a = strchr(s, '\t'), *b = NULL;
    if (a) {
        *a++ = '\0';
        b = strchr(a, '\t');
        if (b) {
            *b++ = '\0';
            unescape(b);
        }
        unescape(a);
    }
    const char *text = a ? a : "";
    if (strcmp(s, "online") == 0) {
        online = true;
        muse_view_online(true, "");
    } else if (strcmp(s, "offline") == 0) {
        online = false;
        muse_view_online(false, text);
    } else if (strcmp(s, "incoming") == 0) {
        if (!working) {
            working = true;
            muse_view_incoming(*text ? text : "Muse から");
        }
    } else if (strcmp(s, "chat") == 0) {
        int number = atoi(text);
        side = number > 0;
        working = false;
        want_past = true;
        past = PAST_NONE;
        past_failed_ms = 0;
        muse_view_chats(b ? b : "");
        muse_view_chat(number);
    } else if (strcmp(s, "chats") == 0) {
        muse_view_chats(text);
    } else if (strcmp(s, "chat-full") == 0) {
        muse_view_notice("サイドは 4 つまでです。長押しすると外せます");
    } else if (strcmp(s, "chat-busy") == 0) {
        muse_view_notice("まだ作業中です。終わってから切り替えられます");
    } else if (strcmp(s, "chat-gone") == 0) {
        muse_view_notice("前のサイドチャットは消されていました。次から新しく始まります");
    } else if (strcmp(s, "past-hidden") == 0) {
        past = PAST_NONE;
        muse_view_older(OLDER_HIDDEN);
    } else if (strcmp(s, "past-more") == 0 || strcmp(s, "past-end") == 0 || strcmp(s, "past-fail") == 0) {
        past = want_past && strcmp(s, "past-end") != 0 ? PAST_MORE : PAST_NONE;
        past_failed_ms = strcmp(s, "past-fail") == 0 ? LV_MAX(lv_tick_get(), 1) : 0;
        muse_view_older(past_failed_ms ? OLDER_FAILED : past == PAST_MORE ? OLDER_IDLE : OLDER_END);
    } else if (strcmp(s, "past") == 0 || strcmp(s, "past-voice") == 0) {
        bool spoken = s[4] != '\0';
        if (want_past)
            muse_view_past(*text ? text : spoken ? SPOKEN : "Muse から", b ? b : "", spoken);
    } else if (strcmp(s, "incoming-voice") == 0) {
        if (!working) {
            working = true;
            muse_view_incoming(SPOKEN);
            muse_view_spoken();
        }
    } else if (strcmp(s, "request") == 0) {
        muse_view_request(text);    /* 返事が終わったあとに届くこともある */
    } else if (strcmp(s, "options") == 0) {
        muse_view_options(text);    /* これも、返事が終わったあとに届くことがある */
    } else if (strcmp(s, "voice-error") == 0) {
        voice_failed(text);
    } else if (!working) {
        return;                     /* 待つのをやめたあとに、行き違いで届いた分 */
    } else if (strcmp(s, "status") == 0) {
        muse_view_status(text);
    } else if (strcmp(s, "text") == 0) {
        muse_view_text(text);
    } else if (strcmp(s, "block") == 0) {
        muse_view_text_end();
    } else if (strcmp(s, "clear") == 0) {
        muse_view_text_clear();
    } else if (strcmp(s, "end") == 0) {
        bool ok = strcmp(text, "done") == 0;
        end_turn(ok ? ROAD_DONE : ROAD_FAILED, ok ? NULL : b);
    }
}

static void take(const char *data, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        if (data[i] == '\n') {
            if (!line_skip && line_len > 0) {
                line[line_len] = '\0';
                handle(line);
            }
            line_len = 0;
            line_skip = false;
            continue;
        }
        if (line_skip || data[i] == '\r')
            continue;
        if (line_len + 1 >= line_cap) {
            size_t cap = line_cap ? line_cap * 2 : 4096;
            char *grown = cap <= ROW_MAX ? realloc(line, cap) : NULL;
            if (!grown) {
                line_skip = true;
                continue;
            }
            line = grown;
            line_cap = cap;
        }
        line[line_len++] = data[i];
    }
}

void muse_link_poll(void)
{
    if (!bridge)
        return;
    if (!running) {
        if (lv_tick_elaps(stopped_ms) >= RESTART_MS)
            start();
        return;
    }
    char buf[4096];
    for (int i = 0; i < 16; i++) {
        int n = muse_proc_read(buf, sizeof buf);
        if (n == 0)
            return;
        if (n < 0) {
            muse_proc_stop();
            running = online = false;
            stopped_ms = lv_tick_get();
            end_turn(ROAD_FAILED, "橋渡しのプログラムが止まりました。");
            muse_view_online(false, "橋渡しを動かせません");
            return;
        }
        take(buf, (size_t)n);
    }
}

/* 見出しと文を 1 行で送る。文の改行などは \\n の形にする */
static bool send_text(const char *head, const char *text)
{
    size_t len = strlen(text), n = strlen(head);
    char *out = malloc(n + len * 2 + 1);
    if (!out)
        return false;
    memcpy(out, head, n);
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        if (c == '\\' || c == '\n' || c == '\t') {
            out[n++] = '\\';
            c = c == '\n' ? 'n' : c == '\t' ? 't' : '\\';
        }
        out[n++] = c;
    }
    out[n++] = '\n';
    bool ok = muse_proc_write(out, n);
    free(out);
    return ok;
}

bool muse_link_send(const char *text)
{
    if (!online || working || !send_text("send\t", text))
        return false;
    working = true;
    muse_view_turn_start(text);
    return true;
}

void muse_link_older(void)
{
    if (past != PAST_MORE || !online || (past_failed_ms && lv_tick_elaps(past_failed_ms) < 15000))
        return;
    if (muse_proc_write("past\n", 5)) {
        past = PAST_READING;
        muse_view_older(OLDER_READING);
    }
}

static bool send_number(const char *what, int number)
{
    char out[24];
    int n = number < 0 ? snprintf(out, sizeof out, "%s\tnew\n", what) : snprintf(out, sizeof out, "%s\t%d\n", what, number);
    return online && !working && muse_proc_write(out, (size_t)n);
}

bool muse_link_chat(int number)
{
    return send_number("chat", number);
}

bool muse_link_rename(int number, const char *name)
{
    char head[24];
    snprintf(head, sizeof head, "rename\t%d\t", number);
    return send_text(head, name);
}

bool muse_link_forget(int number)
{
    return send_number("forget", number);
}

bool muse_link_voice_start(void)
{
    return online && !working && muse_proc_write("voice-start\n", 12);
}

void muse_link_voice_cancel(void)
{
    if (running)
        muse_proc_write("voice-cancel\n", 13);
}

bool muse_link_voice_send(const int16_t *samples, int count)
{
    enum { PART = 6000 };               /* サンプル。1 行は 16 KB */
    static char out[PART * 2 / 3 * 4 + 16];
    if (!online) {
        muse_link_voice_cancel();
        return false;
    }
    if (working)
        muse_link_interrupt();               /* 話している間に、Muse からの声かけが始まっていた。話したほうを先に */
    for (int i = 0; i < count; i += PART) {
        memcpy(out, "voice\t", 6);
        size_t n = 6 + pcm_base64(samples + i, (size_t)LV_MIN(PART, count - i) * 2, out + 6);
        out[n++] = '\n';
        if (!muse_proc_write(out, n))
            return false;
    }
    if (!muse_proc_write("voice-end\n", 10))
        return false;
    working = true;
    muse_view_turn_start(SPOKEN);
    muse_view_spoken();
    muse_view_status("声を送っています");
    return true;
}

void muse_link_interrupt(void)
{
    if (!working)
        return;
    muse_proc_write("stop\n", 5);
    muse_view_text_end();
    muse_view_text("（ここでは待つのをやめました。Muse の作業は続くことがあり、スマホの Muse アプリで見られます）");
    end_turn(ROAD_STOPPED, NULL);
}
