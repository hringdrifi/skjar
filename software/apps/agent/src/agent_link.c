#include "agent_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agent_proc.h"
#include "json.h"

/* ブリッジは 1 フィールドを 4,000 文字（UTF-8 で 16,000 バイトまで）に切る。
 * 1 行は、いちばん長い一覧（50 件）でも 64 KB に収まる */
#define FIELD_MAX   (16 * 1024 + 8)
#define LINE_MAX_   (128 * 1024)
#define SEND_MAX    (40 * 1024)

static const agent_events_t *events;
static bool running;
static char *line_buf;          /* 組み立て中の行 */
static size_t line_len;
static bool line_overflow;      /* 長すぎる行を捨てている途中 */

#define CALL(fn, ...) do { if (ev->fn) ev->fn(__VA_ARGS__); } while (0)

bool agent_link_handle_line(const char *line, const agent_events_t *ev)
{
    char kind[24];
    if (!json_get_string(line, "ev", kind, sizeof kind))
        return false;

    /* 長い文字列を入れる場所（スタックには置かない）。呼び出しは入れ子にならないので、使い回す */
    static char a[FIELD_MAX];
    char id[120], name[120], small[400];

    if (strcmp(kind, "text") == 0) {
        json_get_string(line, "id", id, sizeof id);
        json_get_string(line, "delta", a, sizeof a);
        CALL(text, id, a);
    } else if (strcmp(kind, "text_end") == 0) {
        json_get_string(line, "id", id, sizeof id);
        CALL(text_end, id);
    } else if (strcmp(kind, "tool") == 0) {
        json_get_string(line, "id", id, sizeof id);
        json_get_string(line, "name", name, sizeof name);
        if (json_member_is(line, "state", "start")) {
            json_get_string(line, "summary", a, sizeof a);
            CALL(tool_start, id, name, a);
        } else {
            json_get_string(line, "output", a, sizeof a);
            CALL(tool_end, id, name, json_get_bool(line, "ok", false), a);
        }
    } else if (strcmp(kind, "turn") == 0) {
        if (json_member_is(line, "state", "start")) {
            CALL(turn_start);
        } else {
            char status[24];
            json_get_string(line, "status", status, sizeof status);
            json_get_string(line, "error", a, sizeof a);
            CALL(turn_end, status, a);
        }
    } else if (strcmp(kind, "approval") == 0) {
        json_get_string(line, "id", id, sizeof id);
        json_get_string(line, "title", small, sizeof small);
        json_get_string(line, "detail", a, sizeof a);
        CALL(approval, id, small, a, json_get_bool(line, "can_session", false));
    } else if (strcmp(kind, "approval_done") == 0) {
        json_get_string(line, "id", id, sizeof id);
        CALL(approval_done, id);
    } else if (strcmp(kind, "history") == 0) {
        json_get_string(line, "text", a, sizeof a);
        CALL(history, json_member_is(line, "role", "user"), a);
    } else if (strcmp(kind, "history_end") == 0) {
        CALL(history_end);
    } else if (strcmp(kind, "opened") == 0) {
        json_get_string(line, "agent", name, sizeof name);
        json_get_string(line, "session", id, sizeof id);    /* null なら空 */
        json_get_string(line, "cwd", a, sizeof a);
        json_get_string(line, "model", small, sizeof small);
        CALL(opened, name, id, a, small);
    } else if (strcmp(kind, "session") == 0) {
        json_get_string(line, "session", id, sizeof id);
        json_get_string(line, "model", small, sizeof small);
        CALL(session, id, small);
    } else if (strcmp(kind, "sessions") == 0) {
        static agent_session_t items[AGENT_SESSIONS_MAX];
        int count = 0;
        json_get_string(line, "agent", name, sizeof name);
        for (const char *item = json_array_first(json_member(line, "items"));
             item && count < AGENT_SESSIONS_MAX; item = json_array_next(item)) {
            agent_session_t *s = &items[count];
            if (!json_get_string(item, "id", s->id, sizeof s->id))
                continue;
            json_get_string(item, "title", s->title, sizeof s->title);
            json_get_string(item, "cwd", s->cwd, sizeof s->cwd);
            s->updated_ms = (int64_t)json_get_number(item, "updated", 0);
            count++;
        }
        CALL(sessions, name, items, count);
    } else if (strcmp(kind, "ready") == 0) {
        CALL(ready);
    } else if (strcmp(kind, "closed") == 0) {
        CALL(closed);
    } else if (strcmp(kind, "error") == 0) {
        json_get_string(line, "message", a, sizeof a);
        CALL(error, a);
    }
    /* 知らない ev は読み飛ばす（プロトコルの決まり） */
    return true;
}

static void send_line(const char *line)
{
    if (!running)
        return;
    size_t len = strlen(line);
    if (!agent_proc_write(line, len) || !agent_proc_write("\n", 1))
        fprintf(stderr, "agent: write failed\n");
}

bool agent_link_start(const char *command, const agent_events_t *ev)
{
    agent_link_stop();
    events = ev;
    if (!line_buf)
        line_buf = malloc(LINE_MAX_);
    if (!line_buf)
        return false;
    line_len = 0;
    line_overflow = false;
    if (!agent_proc_start(command))
        return false;
    running = true;
    send_line("{\"op\":\"hello\"}");
    return true;
}

void agent_link_stop(void)
{
    if (!running)
        return;
    running = false;
    agent_proc_stop();
}

bool agent_link_running(void)
{
    return running;
}

void agent_link_poll(void)
{
    if (!running)
        return;
    char chunk[4096];
    /* 1 回に読む量を限る（長い応答が続いても、画面の更新を止めない） */
    for (int round = 0; round < 16; round++) {
        int got = agent_proc_read(chunk, sizeof chunk);
        if (got == 0)
            return;
        if (got < 0) {
            running = false;
            agent_proc_stop();
            if (events && events->lost)
                events->lost();
            return;
        }
        for (int i = 0; i < got; i++) {
            char c = chunk[i];
            if (c == '\n') {
                if (!line_overflow && line_len > 0) {
                    line_buf[line_len] = '\0';
                    if (events)
                        agent_link_handle_line(line_buf, events);
                    if (!running)
                        return;     /* 出来事の中で止められた */
                }
                line_len = 0;
                line_overflow = false;
            } else if (c == '\r') {
                /* Windows の改行 */
            } else if (line_len + 1 < LINE_MAX_) {
                line_buf[line_len++] = c;
            } else {
                line_overflow = true;
            }
        }
    }
}

void agent_link_list(const char *agent, int limit)
{
    char line[160];
    snprintf(line, sizeof line, "{\"op\":\"list\",\"agent\":\"%s\",\"limit\":%d}", agent, limit);
    send_line(line);
}

void agent_link_open(const char *agent, const char *session, const char *cwd)
{
    char q_session[200] = "null", q_cwd[900] = "null";
    if (session && *session)
        json_quote(session, q_session, sizeof q_session);
    if (cwd && *cwd)
        json_quote(cwd, q_cwd, sizeof q_cwd);
    char line[1300];
    snprintf(line, sizeof line, "{\"op\":\"open\",\"agent\":\"%s\",\"session\":%s,\"cwd\":%s}", agent, q_session, q_cwd);
    send_line(line);
}

void agent_link_send(const char *text)
{
    static char quoted[SEND_MAX], line[SEND_MAX + 40];
    if (!json_quote(text, quoted, sizeof quoted)) {
        fprintf(stderr, "agent: the prompt is too long\n");
        return;
    }
    snprintf(line, sizeof line, "{\"op\":\"send\",\"text\":%s}", quoted);
    send_line(line);
}

void agent_link_approve(const char *id, const char *decision)
{
    char q_id[260], line[400];
    json_quote(id, q_id, sizeof q_id);
    snprintf(line, sizeof line, "{\"op\":\"approve\",\"id\":%s,\"decision\":\"%s\"}", q_id, decision);
    send_line(line);
}

void agent_link_interrupt(void)
{
    send_line("{\"op\":\"interrupt\"}");
}

void agent_link_close(void)
{
    send_line("{\"op\":\"close\"}");
}
