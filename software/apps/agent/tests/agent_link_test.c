/* skjar-agent：JSON の読み書き（json.c）と、ブリッジからの行の読み取り（agent_link.c）のテスト */
#include <stdio.h>
#include <string.h>

#include "../src/agent_link.h"
#include "../src/agent_proc.h"
#include "../src/json.h"

static int failures;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

/* agent_link.c が呼ぶ子プロセスの関数。このテストでは子プロセスを動かさず、書いた行を覚えるだけ */
static char written[4096];

bool agent_proc_start(const char *command) { (void)command; written[0] = '\0'; return true; }
int agent_proc_read(char *buf, size_t size) { (void)buf; (void)size; return 0; }
void agent_proc_stop(void) {}
bool agent_proc_write(const char *data, size_t size)
{
    size_t len = strlen(written);
    if (len + size < sizeof written) {
        memcpy(written + len, data, size);
        written[len + size] = '\0';
    }
    return true;
}

static void test_json(void)
{
    const char *line = "{ \"a\" : \"x\\ny\", \"n\": -12.5, \"t\":true, \"o\":{\"a\":\"inner\"}, "
                       "\"list\":[{\"k\":1},{\"k\":2}, {\"k\":3}], \"z\":null, \"last\":\"end\" }";
    char buf[64];
    CHECK(json_get_string(line, "a", buf, sizeof buf) && strcmp(buf, "x\ny") == 0);
    CHECK(json_get_string(line, "last", buf, sizeof buf) && strcmp(buf, "end") == 0);
    CHECK(!json_get_string(line, "missing", buf, sizeof buf) && buf[0] == '\0');
    CHECK(!json_get_string(line, "z", buf, sizeof buf));        /* null は文字列でない */
    CHECK(json_get_number(line, "n", 0) == -12.5);
    CHECK(json_get_number(line, "a", 7) == 7);
    CHECK(json_get_bool(line, "t", false));
    CHECK(json_get_bool(line, "nope", true));
    CHECK(json_member_is(line, "a", "x\ny"));

    /* 入れ子の中の同じ名前は拾わない */
    const char *nested = "{\"o\":{\"a\":\"inner\"},\"a\":\"outer\"}";
    CHECK(json_get_string(nested, "a", buf, sizeof buf) && strcmp(buf, "outer") == 0);

    int count = 0, sum = 0;
    for (const char *e = json_array_first(json_member(line, "list")); e; e = json_array_next(e)) {
        count++;
        sum += (int)json_get_number(e, "k", 0);
    }
    CHECK(count == 3 && sum == 6);
    CHECK(json_array_first("[ ]") == NULL);

    /* \u のエスケープ（サロゲートペアも）と、そのままの UTF-8 */
    CHECK(json_string("\"\\u3042\\ud83d\\ude00\"", buf, sizeof buf) && strcmp(buf, "\xE3\x81\x82\xF0\x9F\x98\x80") == 0);
    CHECK(json_string("\"\xE3\x81\x82\\\"q\\\\\"", buf, sizeof buf) && strcmp(buf, "\xE3\x81\x82\"q\\") == 0);

    /* 入り切らないときは、文字の切れ目で切る（「あ」は 3 バイト） */
    char tiny[6];
    CHECK(json_string("\"\xE3\x81\x82\xE3\x81\x82\xE3\x81\x82\"", tiny, sizeof tiny) && strcmp(tiny, "\xE3\x81\x82") == 0);

    /* 壊れた入力 */
    CHECK(json_member("{\"a\":", "a") != NULL && json_end("{\"a\":") == NULL);
    CHECK(json_member("not json", "a") == NULL);
    CHECK(!json_string("\"open", buf, sizeof buf) || strcmp(buf, "open") == 0);
    CHECK(json_end("[1,2") == NULL);

    char out[64];
    CHECK(json_quote("a\"b\\c\n\t\x01\xE3\x81\x82", out, sizeof out)
          && strcmp(out, "\"a\\\"b\\\\c\\n\\t\\u0001\xE3\x81\x82\"") == 0);
    char small[6];
    CHECK(!json_quote("too long", small, sizeof small) && strcmp(small, "\"\"") == 0);
}

/* 呼ばれた出来事を、1 行ずつ書きためる */
static char seen[4096];

static void note(const char *fmt, const char *a, const char *b, const char *c)
{
    size_t len = strlen(seen);
    snprintf(seen + len, sizeof seen - len, fmt, a, b, c);
}

static void on_ready(void) { note("ready\n", "", "", ""); }
static void on_sessions(const char *agent, const agent_session_t *items, int count)
{
    note("sessions %s", agent, "", "");
    for (int i = 0; i < count; i++) {
        char when[32];
        snprintf(when, sizeof when, "%lld", (long long)items[i].updated_ms);
        note(" [%s|%s|%s", items[i].id, items[i].title, items[i].cwd);
        note("|%s]", when, "", "");
    }
    note("\n", "", "", "");
}
static void on_opened(const char *agent, const char *session, const char *cwd, const char *model)
{
    note("opened %s <%s> %s", agent, session, cwd);
    note(" %s\n", model, "", "");
}
static void on_history(bool from_user, const char *text) { note("history %s %s\n", from_user ? "user" : "assistant", text, ""); }
static void on_history_end(void) { note("history_end\n", "", "", ""); }
static void on_session(const char *session, const char *model) { note("session %s %s\n", session, model, ""); }
static void on_turn_start(void) { note("turn_start\n", "", "", ""); }
static void on_turn_end(const char *status, const char *error) { note("turn_end %s <%s>\n", status, error, ""); }
static void on_text(const char *id, const char *delta) { note("text %s <%s>\n", id, delta, ""); }
static void on_text_end(const char *id) { note("text_end %s\n", id, "", ""); }
static void on_tool_start(const char *id, const char *name, const char *summary) { note("tool_start %s %s <%s>\n", id, name, summary); }
static void on_tool_end(const char *id, const char *name, bool ok, const char *output)
{
    note("tool_end %s %s %s", id, name, ok ? "ok" : "failed");
    note(" <%s>\n", output, "", "");
}
static void on_approval(const char *id, const char *title, const char *detail, bool can_session)
{
    note("approval %s <%s> <%s>", id, title, detail);
    note(" %s\n", can_session ? "session" : "once", "", "");
}
static void on_approval_done(const char *id) { note("approval_done %s\n", id, "", ""); }
static void on_closed(void) { note("closed\n", "", "", ""); }
static void on_error(const char *message) { note("error <%s>\n", message, "", ""); }

static const agent_events_t events = {
    .ready = on_ready, .sessions = on_sessions, .opened = on_opened, .history = on_history,
    .history_end = on_history_end, .session = on_session, .turn_start = on_turn_start, .turn_end = on_turn_end,
    .text = on_text, .text_end = on_text_end, .tool_start = on_tool_start, .tool_end = on_tool_end,
    .approval = on_approval, .approval_done = on_approval_done, .closed = on_closed, .error = on_error,
};

static bool handled(const char *line, const char *expect)
{
    seen[0] = '\0';
    bool ok = agent_link_handle_line(line, &events);
    if (strcmp(seen, expect) != 0) {
        fprintf(stderr, "line: %s\n  got:    %s  wanted: %s", line, seen, expect);
        return false;
    }
    return ok;
}

static void test_events(void)
{
    CHECK(handled("{\"ev\":\"ready\",\"v\":1,\"agents\":[\"claude\",\"codex\"],\"cwd\":\"C:\\\\x\"}", "ready\n"));
    CHECK(handled("{\"ev\":\"sessions\",\"agent\":\"codex\",\"items\":["
                  "{\"id\":\"a\",\"title\":\"T1\",\"cwd\":\"C:\\\\p\",\"updated\":1796083579000},"
                  "{\"title\":\"no id\"},"
                  "{\"id\":\"b\",\"title\":\"\",\"cwd\":\"\",\"updated\":5}]}",
                  "sessions codex [a|T1|C:\\p|1796083579000] [b|||5]\n"));
    CHECK(handled("{\"ev\":\"sessions\",\"agent\":\"claude\",\"items\":[]}", "sessions claude\n"));
    CHECK(handled("{\"ev\":\"opened\",\"agent\":\"claude\",\"session\":null,\"cwd\":\"/p\",\"model\":\"\"}", "opened claude <> /p \n"));
    CHECK(handled("{\"ev\":\"history\",\"role\":\"user\",\"text\":\"hi\"}", "history user hi\n"));
    CHECK(handled("{\"ev\":\"history\",\"role\":\"assistant\",\"text\":\"yo\"}", "history assistant yo\n"));
    CHECK(handled("{\"ev\":\"history_end\"}", "history_end\n"));
    CHECK(handled("{\"ev\":\"session\",\"session\":\"s9\",\"model\":\"m\"}", "session s9 m\n"));
    CHECK(handled("{\"ev\":\"turn\",\"state\":\"start\"}", "turn_start\n"));
    CHECK(handled("{\"ev\":\"turn\",\"state\":\"end\",\"status\":\"ok\"}", "turn_end ok <>\n"));
    CHECK(handled("{\"ev\":\"turn\",\"state\":\"end\",\"status\":\"error\",\"error\":\"boom\"}", "turn_end error <boom>\n"));
    CHECK(handled("{\"ev\":\"text\",\"id\":\"m1\",\"delta\":\"a\\nb\"}", "text m1 <a\nb>\n"));
    CHECK(handled("{\"ev\":\"text_end\",\"id\":\"m1\"}", "text_end m1\n"));
    CHECK(handled("{\"ev\":\"tool\",\"id\":\"t\",\"state\":\"start\",\"name\":\"Bash\",\"summary\":\"ls\"}", "tool_start t Bash <ls>\n"));
    CHECK(handled("{\"ev\":\"tool\",\"id\":\"t\",\"state\":\"end\",\"name\":\"Bash\",\"ok\":false,\"output\":\"no\"}", "tool_end t Bash failed <no>\n"));
    CHECK(handled("{\"ev\":\"approval\",\"id\":\"0\",\"title\":\"Run\",\"tool\":\"shell\",\"detail\":\"rm x\",\"can_session\":true}",
                  "approval 0 <Run> <rm x> session\n"));
    CHECK(handled("{\"ev\":\"approval_done\",\"id\":\"0\"}", "approval_done 0\n"));
    CHECK(handled("{\"ev\":\"closed\"}", "closed\n"));
    CHECK(handled("{\"ev\":\"error\",\"op\":\"send\",\"message\":\"no open session\"}", "error <no open session>\n"));
    /* 知らない ev は読み飛ばす。ev のない行、JSON でない行は false */
    CHECK(handled("{\"ev\":\"from_the_future\",\"x\":1}", ""));
    CHECK(!handled("{\"op\":\"hello\"}", ""));
    CHECK(!handled("ssh: connect to host pc port 22: Connection refused", ""));
}

static void test_requests(void)
{
    CHECK(agent_link_start("fake", &events));
    agent_link_list("codex", 30);
    agent_link_open("claude", NULL, NULL);
    agent_link_open("codex", "id-1", "C:\\Users\\me\\a \"b\"");
    agent_link_send("say \"hi\"\n\xE3\x81\x82");
    agent_link_approve("a1", "allow_session");
    agent_link_interrupt();
    agent_link_close();
    const char *expect =
        "{\"op\":\"hello\"}\n"
        "{\"op\":\"list\",\"agent\":\"codex\",\"limit\":30}\n"
        "{\"op\":\"open\",\"agent\":\"claude\",\"session\":null,\"cwd\":null}\n"
        "{\"op\":\"open\",\"agent\":\"codex\",\"session\":\"id-1\",\"cwd\":\"C:\\\\Users\\\\me\\\\a \\\"b\\\"\"}\n"
        "{\"op\":\"send\",\"text\":\"say \\\"hi\\\"\\n\xE3\x81\x82\"}\n"
        "{\"op\":\"approve\",\"id\":\"a1\",\"decision\":\"allow_session\"}\n"
        "{\"op\":\"interrupt\"}\n"
        "{\"op\":\"close\"}\n";
    if (strcmp(written, expect) != 0)
        fprintf(stderr, "got:\n%swanted:\n%s", written, expect);
    CHECK(strcmp(written, expect) == 0);
    agent_link_stop();
}

int main(void)
{
    test_json();
    test_events();
    test_requests();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("agent-link-test: ok\n");
    return 0;
}
