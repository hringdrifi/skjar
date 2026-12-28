#include "demo.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "muse_view.h"

#define CHAR_MS 24      /* 文章が届く速さ（1 字） */

typedef enum { STATUS, TEXT, EDIT, COMMAND, APPROVAL, FINISH, FAIL } kind_t;

typedef struct {
    kind_t kind;
    int wait_ms;                /* 前の出来事からの間 */
    const char *a, *b;
    int added, removed;
    bool bad;                   /* COMMAND：失敗した */
} step_t;

typedef struct {
    const char *request;
    const step_t *steps;
} scene_t;

static const step_t fix[] = {
    { STATUS, 700, "針の動きを調べています", NULL, 0, 0, false },
    { STATUS, 1500, "tune_view.c を直しています", NULL, 0, 0, false },
    { EDIT, 1200, "software/apps/tune/src/tune_view.c", NULL, 8, 2, false },
    { STATUS, 400, "答えを書いています", NULL, 0, 0, false },
    { TEXT, 500, "直しました。針の動きがなめらかになります。", NULL, 0, 0, false },
    { FINISH, 300, NULL, NULL, 0, 0, false },
};

static const step_t why[] = {
    { STATUS, 1600, "答えを書いています", NULL, 0, 0, false },
    { TEXT, 300,
      "マイクの生の値を、そのまま針に出していたためです。\n\n"
      "原因は 2 つありました。\n"
      "1. 音の出始めは、測った高さが大きくぶれる\n"
      "2. 画面を描くたびに、最新の値だけを使っていた\n\n"
      "そこで、直前の値と混ぜてから針に渡すようにしました。急に音が変わったときは混ぜる量を減らすので、"
      "別の弦に移っても針は遅れません。\n\n"
      "まだ確かめていないこと：\n"
      "- 低い音（E の弦）での見え方\n"
      "- まわりがうるさい部屋での動き\n\n"
      "気になるようなら、混ぜる量を設定で変えられるようにもできます。いまは 0.2 に決め打ちしています。",
      NULL, 0, 0, false },
    { FINISH, 300, NULL, NULL, 0, 0, false },
};

static const step_t test[] = {
    { STATUS, 900, "テストの動かし方を調べています", NULL, 0, 0, false },
    { APPROVAL, 1400, "このコマンドを実行していい？", "py tools\\build_windows.py --test\n\nC:\\Users\\me\\repos\\skjar\\software", 0, 0, false },
    { STATUS, 100, "テストを動かしています", NULL, 0, 0, false },
    { COMMAND, 3000, "build_windows.py --test", NULL, 0, 0, false },
    { STATUS, 300, "答えを書いています", NULL, 0, 0, false },
    { TEXT, 500, "テストは全部通りました。実機での見え方は、まだ確かめていません。", NULL, 0, 0, false },
    { FINISH, 300, NULL, NULL, 0, 0, false },
};

static const step_t code[] = {
    { STATUS, 1200, "答えを書いています", NULL, 0, 0, false },
    { TEXT, 300,
      "混ぜているのはこの関数です。\n\n"
      "```c\n"
      "static float smooth(float now)\n"
      "{\n"
      "    static float last;\n"
      "    float d = fabsf(now - last);\n"
      "    float k = d > 30.0f ? 0.8f : 0.2f;   /* 大きく動いたら、すぐ追いつく */\n"
      "\n"
      "    last += (now - last) * k;\n"
      "    return last;\n"
      "}\n"
      "```\n\n"
      "30 はセント（半音の 100 分の 1）です。",
      NULL, 0, 0, false },
    { FINISH, 300, NULL, NULL, 0, 0, false },
};

static const step_t broken[] = {
    { STATUS, 900, "接続を待っています", NULL, 0, 0, false },
    { FAIL, 2200, "PC とのつながりが切れました。ネットワークを確かめて、もう一度送ってください。", NULL, 0, 0, false },
};

/* 場面の最後は FINISH か FAIL */
static const scene_t scenes[] = {
    { "針の揺れを小さくして", fix },
    { "なぜ揺れていたの？", why },
    { "テストして", test },
    { "混ぜているところのコードを見せて", code },
    { "実機にも入れて", broken },
};

static int scene_index;
static const step_t *step;          /* 次の出来事。NULL なら動いていない */
static const char *text_left;       /* 届いている途中の文章 */
static bool waiting;                /* 承認を待っている */
static uint32_t last_ms;

static void start(const char *request)
{
    const scene_t *s = &scenes[scene_index];
    scene_index = (scene_index + 1) % (int)(sizeof scenes / sizeof scenes[0]);
    step = s->steps;
    text_left = NULL;
    waiting = false;
    last_ms = lv_tick_get();
    muse_view_turn_start(request ? request : s->request);
}

void demo_next(void)
{
    if (!step)
        start(NULL);
}

bool demo_send(const char *request)
{
    if (step)
        return false;
    start(request);
    return true;
}

void demo_approve(const char *decision)
{
    if (!waiting)
        return;
    waiting = false;
    last_ms = lv_tick_get();
    muse_view_approval_done();
    if (strcmp(decision, "deny") == 0) {
        step = NULL;
        muse_view_text("コマンドは動かしませんでした。テストは確かめていません。");
        muse_view_turn_end(ROAD_DONE, NULL);
    }
}

void demo_interrupt(void)
{
    if (!step)
        return;
    step = NULL;
    waiting = false;
    muse_view_turn_end(ROAD_STOPPED, NULL);
}

/* 1 字（UTF-8）送る */
static void send_char(void)
{
    char one[8];
    size_t n = 1;
    while (n < 6 && ((unsigned char)text_left[n] & 0xC0) == 0x80)
        n++;
    memcpy(one, text_left, n);
    one[n] = '\0';
    text_left += n;
    muse_view_text(one);
}

void demo_poll(void)
{
    if (!step || waiting)
        return;
    uint32_t now = lv_tick_get();
    if (text_left) {
        while (*text_left && now - last_ms >= CHAR_MS) {
            last_ms += CHAR_MS;
            send_char();
        }
        if (!*text_left) {
            text_left = NULL;
            last_ms = now;
            muse_view_text_end();
            step++;
        }
        return;
    }
    if (now - last_ms < (uint32_t)step->wait_ms)
        return;
    last_ms = now;
    const step_t *s = step;
    switch (s->kind) {
    case STATUS:
        muse_view_status(s->a);
        break;
    case TEXT:
        text_left = s->a;
        return;
    case EDIT:
        muse_view_edit(s->a, s->added, s->removed, true);
        break;
    case COMMAND:
        muse_view_command(s->a, !s->bad);
        break;
    case APPROVAL:
        waiting = true;
        step++;
        muse_view_approval(s->a, s->b, true);
        return;
    case FINISH:
        step = NULL;
        muse_view_turn_end(ROAD_DONE, NULL);
        return;
    case FAIL:
        step = NULL;
        muse_view_turn_end(ROAD_FAILED, s->a);
        return;
    }
    step++;
}
