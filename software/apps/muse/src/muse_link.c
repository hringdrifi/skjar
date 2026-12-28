#include "muse_link.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "muse_proc.h"
#include "muse_view.h"

#define RESTART_MS  5000
#define ROW_MAX    (512 * 1024)    /* 1 行の上限。答えは 64 KB まで（SDK）なので、足りる */

static const char *bridge;
static bool running, online, working;
static uint32_t stopped_ms;
static char *line;
static size_t line_len, line_cap;
static bool line_skip;              /* 長すぎる行を、次の改行まで捨てている */

static void start(void)
{
    line_len = 0;
    line_skip = false;
    running = muse_proc_start(bridge);
    stopped_ms = lv_tick_get();
}

void link_open(const char *command)
{
    bridge = command;
    muse_view_online(false, "Muse につないでいます");
    start();
}

void link_close(void)
{
    muse_proc_stop();
    running = online = false;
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

void link_poll(void)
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

bool link_send(const char *text)
{
    if (!online || working)
        return false;
    size_t len = strlen(text), n = 0;
    char *out = malloc(len * 2 + 8);
    if (!out)
        return false;
    memcpy(out, "send\t", 5);
    n = 5;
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
    if (ok) {
        working = true;
        muse_view_turn_start(text);
    }
    return ok;
}

void link_interrupt(void)
{
    if (!working)
        return;
    muse_proc_write("stop\n", 5);
    muse_view_text_end();
    muse_view_text("（ここでは待つのをやめました。Muse の作業は続くことがあり、スマホの Muse アプリで見られます）");
    end_turn(ROAD_STOPPED, NULL);
}
