/* 本物の画面に打って、送られる文を確かめる。橋渡し、キーボード、設定のファイルは使わない。 */
#include "../src/muse_ime.h"
#include "../src/muse_view.h"

#include <stdio.h>
#include <string.h>

#include "keys_source.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s (sent: %s)\n", __LINE__, #x, sent); return 1; } } while (0)

static char sent[4096], decision[32];
static bool quit;
static int talks, talk_sent, talk_dropped;

const char *settings_dir(void) { return ""; }

static bool send(const char *text)
{
    snprintf(sent, sizeof sent, "%s", text);
    return true;
}
static void approve(const char *d) { snprintf(decision, sizeof decision, "%s", d); }
static void on_quit(void) { quit = true; }
static bool on_talk(void)
{
    talks++;
    muse_view_talk(true, true, 0.5f, 0);
    return true;
}
static void on_talk_end(bool ok)
{
    *(ok ? &talk_sent : &talk_dropped) += 1;
    muse_view_talk(false, false, 0, 0);
}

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

static void hold(int x, int y, int to_x, int to_y)
{
    lv_obj_update_layout(lv_screen_active());
    point = (lv_point_t){ x, y };
    down = true;
    lv_indev_read(pointer);
    point = (lv_point_t){ to_x, to_y };
    lv_indev_read(pointer);
    lv_indev_read(pointer);
    down = false;
    lv_indev_read(pointer);
}

/* 画面の時計を進める */
static void run(int ms)
{
    for (; ms > 0; ms -= 20) {
        lv_tick_inc(20);
        muse_view_poll();
    }
}

/* その文を出している字の左端。なければ −1 */
static int find(lv_obj_t *obj, const char *text)
{
    if (lv_obj_is_hidden(obj))
        return -1;
    if (lv_obj_check_type(obj, &lv_label_class) && strcmp(lv_label_get_text(obj), text) == 0) {
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        return a.x1;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        int x = find(lv_obj_get_child(obj, (int32_t)i), text);
        if (x != -1)
            return x;
    }
    return -1;
}

static int left(const char *text)
{
    lv_obj_update_layout(lv_screen_active());
    return find(lv_screen_active(), text);
}

/* 指を (x, y) から dx、dy だけ、ms かけて動かす。離すのは lift */
static void drag(int x, int y, int dx, int dy, int ms)
{
    lv_obj_update_layout(lv_screen_active());
    down = true;
    for (int t = 0; t <= ms; t += 20) {
        point = (lv_point_t){ x + dx * t / ms, y + dy * t / ms };
        lv_indev_read(pointer);
        run(20);
    }
}

static void lift(void)
{
    down = false;
    lv_indev_read(pointer);
}

static int test_drag(void)
{
    enum { HOME = 788 };
    char q[8] = "q0", a[8] = "a0";
    for (int i = 0; i < 6; i++) {
        q[1] = a[1] = (char)('0' + i);
        muse_view_turn_start(q);
        muse_view_text(a);
        muse_view_turn_end(ROAD_DONE, NULL);
    }
    run(2000);
    CHECK(left("q5") == HOME && left("a5") == HOME);

    /* ゆっくり右へ：途中は指についてきて、離すと 1 つ前の点が、いつもの位置に止まる */
    drag(500, 80, 134, 0, 600);
    /* 左の見出しは指と同じだけ、いちばん新しい点は、右端の置き場所へ向かうので指より速く動く */
    CHECK(left("q4") > HOME - 380 + 100 && left("q4") <= HOME - 380 + 134);
    CHECK(left("q5") > HOME + 100 && left("a5") == left("q5"));
    drag(634, 80, 190, 0, 600);
    lift();
    run(2000);
    CHECK(left("q4") == HOME && left("a4") == HOME);

    /* 少しだけ動かして止めてから離すと、元の点に戻る */
    drag(500, 80, 100, 0, 400);
    drag(600, 80, 0, 0, 200);
    lift();
    run(2000);
    CHECK(left("q4") == HOME);

    /* はじく：短くても次の点へ。答えの上からでもよい */
    drag(1200, 250, 90, 0, 120);
    lift();
    run(2000);
    CHECK(left("q3") == HOME);
    drag(1200, 250, -90, 0, 120);
    lift();
    run(2000);
    CHECK(left("q4") == HOME);

    /* 長く動かすと、いくつも進む。端より先へは行かない */
    drag(100, 80, 1500, 0, 1000);
    drag(1600, 80, 0, 0, 200);
    lift();
    run(2000);
    CHECK(left("q0") == HOME);
    drag(1600, 80, -1500, 0, 1000);
    lift();
    run(2000);
    drag(1600, 80, -1500, 0, 1000);
    lift();
    run(2000);
    CHECK(left("q5") == HOME);

    /* 縦に動かしても、点は変わらない */
    drag(1200, 200, 30, 150, 300);
    lift();
    run(1000);
    CHECK(left("q5") == HOME);

    /* 過去の見出しに触れると、その点へ */
    tap(HOME - 380 + 60, 180);
    run(2000);
    CHECK(left("q4") == HOME);

    /* ドラッグの途中で古い会話が足されても、見ている点はそのまま */
    drag(500, 80, 100, 0, 400);
    int before = left("q4");
    muse_view_past("old", "o", false);
    drag(600, 80, 0, 0, 100);
    CHECK(LV_ABS(left("q4") - before) <= 2);
    lift();
    run(2000);
    CHECK(left("q4") == HOME);
    /* ドラッグの途中で次の会話が始まると、そちらへ移る */
    drag(500, 80, 100, 0, 400);
    muse_view_turn_start("next");
    lift();
    run(2000);
    CHECK(left("next") == HOME);
    muse_view_turn_end(ROAD_DONE, NULL);

    /* 右側に収まらないほど新しい点があっても、近い点は重ならず、触れた点へ移れる */
    char r[8];
    for (int i = 0; i < 60; i++) {
        snprintf(r, sizeof r, "r%d", i);
        muse_view_turn_start(r);
        muse_view_turn_end(ROAD_DONE, NULL);
    }
    run(3000);
    for (int i = 0; i < 12; i++) {
        drag(100, 80, 1700, 0, 400);
        drag(1800, 80, 0, 0, 200);
        lift();
        run(1500);
    }
    int at = -1;
    for (int i = 0; i < 60; i++) {
        snprintf(r, sizeof r, "r%d", i);
        if (left(r) == HOME)
            at = i;
    }
    CHECK(at >= 0 && at < 30);
    tap(800 + 60 + 44 * 2, 84);
    run(2000);
    snprintf(r, sizeof r, "r%d", at + 3);
    CHECK(left(r) == HOME);
    return 0;
}

int main(void)
{
    static const muse_actions_t actions = { .send = send, .approve = approve, .quit = on_quit,
                                             .talk = on_talk, .talk_end = on_talk_end };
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

    /* 話す：離すと送る。少しずれても送る。外へずらすとやめる */
    hold(165, 440, 165, 440);
    CHECK(talks == 1 && talk_sent == 1 && talk_dropped == 0);
    hold(165, 440, 240, 460);
    CHECK(talks == 2 && talk_sent == 2);
    hold(165, 440, 165, 300);
    CHECK(talks == 3 && talk_sent == 2 && talk_dropped == 1);
    muse_view_key('t' | KEYS_CTRL);
    type("abc");                    /* 話している間のキーは、欄に入らない */
    muse_view_key('t' | KEYS_CTRL);
    CHECK(talks == 4 && talk_sent == 3);
    muse_view_key('t' | KEYS_CTRL);
    muse_view_key('`');
    CHECK(talks == 5 && talk_dropped == 2 && !quit);
    muse_view_online(false, "x");
    hold(165, 440, 165, 440);
    CHECK(talks == 5);
    muse_view_online(true, "");

    muse_view_key(KEYS_ENTER);      /* 広げる */
    tap(40, 32);
    CHECK(!quit);
    tap(40, 32);
    CHECK(quit);
    if (test_drag())
        return 1;
    muse_ime_close();
    puts("muse ime: ok");
    return 0;
}
