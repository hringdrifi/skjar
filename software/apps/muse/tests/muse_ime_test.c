/* 本物の画面に打って、送られる文を確かめる。橋渡し、キーボード、設定のファイルは使わない。 */
#include "../src/muse_ime.h"
#include "../src/muse_view.h"

#include <stdio.h>
#include <string.h>

#include "keys_source.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s (sent: %s)\n", __LINE__, #x, sent); return 1; } } while (0)

static char sent[4096], decision[32];
static bool quit;

const char *settings_dir(void) { return ""; }

static bool send(const char *text)
{
    snprintf(sent, sizeof sent, "%s", text);
    return true;
}
static void approve(const char *d) { snprintf(decision, sizeof decision, "%s", d); }
static void on_quit(void) { quit = true; }

static void type(const char *s)
{
    while (*s)
        muse_view_key((unsigned char)*s++);
}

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
    point = (lv_point_t){ x, y };
    down = true;
    lv_indev_read(pointer);
    down = false;
    lv_indev_read(pointer);
}

int main(void)
{
    static const muse_actions_t actions = { .send = send, .approve = approve, .quit = on_quit };
    lv_init();
    lv_display_create(1920, 480);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_pointer);
    muse_view_create(lv_screen_active(), NULL, &actions, 16, 1.2f);

    /* 文の途中に入れる。変換してからかなに戻しても、欄の字は増えも減りもしない */
    type("A!");
    muse_view_key(KEYS_LEFT);
    muse_view_key(KEYS_CTRL | ' ');
    type("nihonngo ");
    CHECK(muse_ime_composing());
    muse_view_key(KEYS_SHIFT | KEYS_LEFT);
    muse_view_key(KEYS_TAB);
    type(" ");
    muse_view_key(KEYS_ESC);
    CHECK(muse_ime_composing());
    muse_view_key(KEYS_ENTER);
    CHECK(!sent[0] && !muse_ime_composing());
    muse_view_key(KEYS_ENTER);
    CHECK(strcmp(sent, "Aにほんご!") == 0);

    /* カタカナ、1 字消す、取り消し */
    type("tesuto");
    muse_view_key(KEYS_CTRL | 'k');
    type("kana");
    muse_view_key(KEYS_BACKSPACE);
    muse_view_key(KEYS_ENTER);
    type("keshi");
    muse_view_key(KEYS_ESC);
    CHECK(!muse_ime_composing());
    muse_view_key(KEYS_ENTER);
    CHECK(strcmp(sent, "テストか") == 0);

    /* 変換の途中で次を打つと、確定して続く。最後の n は「ん」になる */
    type("ka na");
    muse_view_key(KEYS_ENTER);
    type("hon");
    muse_view_key(KEYS_ENTER);
    muse_view_key(KEYS_ENTER);
    size_t len = strlen(sent), tail = strlen("なほん");
    CHECK(len > tail && strcmp(sent + len - tail, "なほん") == 0);

    /* 承認が割り込んでも、打ちかけのローマ字は答えにならない */
    muse_view_turn_start("test");
    type("ky");
    muse_view_approval("test", "test", true);
    type("ou");
    CHECK(!decision[0] && muse_ime_composing());
    muse_view_key(KEYS_ENTER);
    CHECK(!decision[0] && !muse_ime_composing());
    type("n");
    CHECK(strcmp(decision, "deny") == 0);
    muse_view_approval_done();
    muse_view_turn_end(ROAD_DONE, NULL);
    muse_view_key(KEYS_ENTER);
    CHECK(strcmp(sent, "きょう") == 0);

    /* 欄が空なら、日本語のままでも ` と Space は画面を動かすキー */
    type("` ");
    CHECK(!muse_ime_composing());

    /* 長く打ってもあふれない */
    static char all[2048];
    for (int i = 0; i < 60; i++) {
        type("nyuuryoku");
        strcat(all, "にゅうりょく");
    }
    muse_view_key(KEYS_ENTER);
    muse_view_key(KEYS_ENTER);
    CHECK(strcmp(sent, all) == 0);

    /* 触る：候補の 1 番、切り替えのボタン、× */
    type("ai ");
    tap(80, 374);
    CHECK(!muse_ime_composing());
    tap(70, 444);
    type("xyz");
    muse_view_key(KEYS_ENTER);
    len = strlen(sent);
    CHECK(len > 3 && strcmp(sent + len - 3, "xyz") == 0);
    CHECK(!quit);
    muse_view_key(KEYS_ENTER);      /* 広げる */
    tap(40, 32);
    CHECK(!quit);
    tap(40, 32);
    CHECK(quit);
    muse_ime_close();
    puts("muse ime: ok");
    return 0;
}
