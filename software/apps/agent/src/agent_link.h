/*
 * ブリッジとの行のやり取り（skjar-agent 用。仕様は software/apps/agent/protocol.md）。
 * 受けた行を読んで、出来事ごとの関数を呼ぶ。送る行を組み立てる。
 * 子プロセスの扱いは agent_proc.c。行の読み取り（agent_link_handle_line）は、子プロセスなしで試せる。
 */
#ifndef SKJAR_AGENT_LINK_H
#define SKJAR_AGENT_LINK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char id[80];
    char title[400];
    char cwd[400];
    int64_t updated_ms;     /* UNIX 時刻（ミリ秒） */
} agent_session_t;

#define AGENT_SESSIONS_MAX 50

/* ブリッジからの出来事。要らないものは NULL でよい。文字列は、呼ばれている間だけ有効 */
typedef struct {
    void (*ready)(void);
    void (*sessions)(const char *agent, const agent_session_t *items, int count);
    void (*opened)(const char *agent, const char *session, const char *cwd, const char *model);
    void (*history)(bool from_user, const char *text);
    void (*history_end)(void);
    void (*session)(const char *session, const char *model);
    void (*turn_start)(void);
    void (*turn_end)(const char *status, const char *error);    /* status：ok / error / interrupted */
    void (*text)(const char *id, const char *delta);
    void (*text_end)(const char *id);
    void (*tool_start)(const char *id, const char *name, const char *summary);
    void (*tool_end)(const char *id, const char *name, bool ok, const char *output);
    void (*approval)(const char *id, const char *title, const char *detail, bool can_session);
    void (*approval_done)(const char *id);
    void (*closed)(void);
    void (*error)(const char *message);
    void (*lost)(void);     /* ブリッジが終わった（SSH が切れた、起動できなかった） */
} agent_events_t;

/* ブリッジを起動して hello を送る。起動できたら true */
bool agent_link_start(const char *command, const agent_events_t *events);
void agent_link_stop(void);
bool agent_link_running(void);

/* 定期的に呼ぶ。届いた行を読んで、出来事の関数を呼ぶ */
void agent_link_poll(void);

/* 送る。agent は "claude" か "codex"。session が NULL なら新しいセッション、cwd が NULL ならおまかせ */
void agent_link_list(const char *agent, int limit);
void agent_link_open(const char *agent, const char *session, const char *cwd);
void agent_link_send(const char *text);
void agent_link_approve(const char *id, const char *decision);  /* allow / allow_session / deny */
void agent_link_interrupt(void);
void agent_link_close(void);

/* 1 行を読んで、出来事の関数を呼ぶ（テスト用に外へ出してある）。読めた行なら true */
bool agent_link_handle_line(const char *line, const agent_events_t *events);

#endif /* SKJAR_AGENT_LINK_H */
