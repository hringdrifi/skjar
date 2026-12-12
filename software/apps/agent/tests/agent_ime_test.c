/* 実際の入力欄と JSON 送信を確認する。SSH、キーボード、学習履歴は使わない。 */
#include "../src/agent_view.h"
#include "../src/agent_ime.h"
#include "../src/agent_proc.h"
#include "keys_source.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n%s\n", __LINE__, #x, sent); return 1; } } while (0)
static char sent[4096];

bool agent_proc_start(const char *cmd) { (void)cmd; return true; }
void agent_proc_stop(void) {}
int agent_proc_read(char *data, size_t size) { (void)data; (void)size; return 0; }
bool agent_proc_write(const char *data, size_t size)
{
    size_t len = strlen(sent);
    if (len + size >= sizeof sent)
        return false;
    memcpy(sent + len, data, size);
    sent[len + size] = 0;
    return true;
}

void keys_source_open(lv_display_t *d, keys_cb_t cb) { (void)d; (void)cb; }
void keys_source_set_editor(bool on) { (void)on; }
void keys_source_suppress_repeat(bool on) { (void)on; }
void keys_source_enable(bool on) { (void)on; }
void keys_source_poll(void) {}
const char *settings_dir(void) { return ""; }

static void type(const char *s)
{
    while (*s)
        agent_view_demo_key((unsigned char)*s++);
}

static void key(uint32_t k) { agent_view_demo_key(k); }

static lv_indev_t *pointer;
static lv_point_t point;
static bool down;

static void read_pointer(lv_indev_t *device, lv_indev_data_t *data)
{
    (void)device;
    data->point = point;
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void tap(int x, int y)
{
    lv_obj_update_layout(lv_screen_active());
    point = (lv_point_t){x, y};
    down = true;
    lv_indev_read(pointer);
    down = false;
    lv_indev_read(pointer);
}

int main(void)
{
    lv_init();
    lv_display_create(1920, 480);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_pointer);
    agent_view_create(lv_screen_active(), NULL, NULL, NULL);
    CHECK(agent_link_start("mock", NULL));
    agent_view_demo_line("{\"ev\":\"opened\",\"agent\":\"codex\",\"session\":\"a\"}");
    sent[0] = 0;
    type("A!");
    key(KEYS_LEFT);
    key(KEYS_CTRL | ' ');
    type("nihonngo ");
    CHECK(agent_ime_composing());
    key(KEYS_SHIFT | KEYS_LEFT);
    key(KEYS_RIGHT);
    key(KEYS_ESC);
    CHECK(agent_ime_composing());
    key(KEYS_ENTER);
    CHECK(!sent[0] && !agent_ime_composing());
    key(KEYS_ENTER);
    CHECK(strstr(sent, "Aにほんご!") != NULL);
    sent[0] = 0;
    type("tesuto");
    key(KEYS_CTRL | 'k');
    type("kana");
    key(KEYS_BACKSPACE);
    key(KEYS_ESC);
    CHECK(!sent[0] && !agent_ime_composing());
    type("kyouhaiitennkidesu ");
    agent_view_demo_line("{\"ev\":\"approval\",\"id\":\"1\",\"title\":\"test\",\"detail\":\"test\"}");
    key(KEYS_ENTER);
    type("ysn");
    CHECK(!sent[0] && agent_ime_composing());
    agent_view_demo_line("{\"ev\":\"approval_done\",\"id\":\"1\"}");
    key(KEYS_ENTER);
    CHECK(!sent[0] && !agent_ime_composing());
    key(KEYS_ENTER);
    CHECK(strstr(sent, "\"text\":\"テスト") && strstr(sent, "です"));
    puts(sent);
    sent[0] = 0;
    type("kana ");
    tap(400, 383); /* 候補 1 */
    CHECK(!sent[0]);
    if (agent_ime_composing())
        key(KEYS_ENTER);
    type("ai");
    tap(1840, 450); /* Commit */
    CHECK(!agent_ime_composing() && !sent[0]);
    tap(380, 450); /* ABC */
    type("xyz");
    tap(1840, 450); /* Send */
    CHECK(strstr(sent, "あいxyz"));
    agent_ime_close();
    agent_link_stop();
    return 0;
}
