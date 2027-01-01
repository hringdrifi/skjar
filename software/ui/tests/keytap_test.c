/* keytap.c の判定のテスト（LVGL を使わない） */
#include <stdio.h>
#include <string.h>

#include "../src/keytap.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

/* 送られたものを記録する */
static int downs[KEYTAP_MAX_KEYS], ups[KEYTAP_MAX_KEYS];
static bool is_down[KEYTAP_MAX_KEYS], is_held[KEYTAP_MAX_KEYS];

static void on_key(int i, bool down, void *u)
{
    (void)u;
    if (down)
        downs[i]++;
    else
        ups[i]++;
    is_down[i] = down;
}

static void on_held(int i, bool held, void *u)
{
    (void)u;
    is_held[i] = held;
}

static uint32_t now;

static void start(void)
{
    static const keytap_output_t out = { .key = on_key, .held = on_held };
    memset(downs, 0, sizeof downs);
    memset(ups, 0, sizeof ups);
    memset(is_down, 0, sizeof is_down);
    memset(is_held, 0, sizeof is_held);
    now = 1000;
    keytap_init(&out);
}

/* 10 ms 進めて、キーの上の指を渡す（contacts は fingers と同じ数） */
static bool step(const keytap_finger_t *f, int n)
{
    now += 10;
    return keytap_update(f, n, n, now);
}

static bool none(void)
{
    return step(NULL, 0);
}

int main(void)
{
    /* 触れて、動かさずに離す：触れている間は送らず、離したときに押して、すぐ離す */
    start();
    keytap_finger_t a = { 3, 500, 200 };
    for (int i = 0; i < 20; i++)
        CHECK(!step(&a, 1));
    CHECK(is_held[3] && downs[3] == 0);
    CHECK(!none());
    CHECK(!is_held[3] && downs[3] == 1 && is_down[3]);
    for (int i = 0; i < 5; i++)
        CHECK(!none());
    CHECK(ups[3] == 1 && !is_down[3]);

    /* 少し動いても（指のぶれ）、打つ */
    start();
    a = (keytap_finger_t){ 3, 500, 200 };
    CHECK(!step(&a, 1));
    a.x += 20;
    a.y -= 15;
    CHECK(!step(&a, 1));
    CHECK(!none());
    CHECK(downs[3] == 1);

    /* 触れたまま動かす：打たずに、スワイプ */
    start();
    a = (keytap_finger_t){ 3, 500, 200 };
    CHECK(!step(&a, 1));
    a.x += 30;
    CHECK(!step(&a, 1));
    a.x += 30;
    CHECK(step(&a, 1));
    CHECK(!is_held[3] && downs[3] == 0);
    /* そのあと離しても、打たない */
    for (int i = 0; i < 5; i++)
        CHECK(!none());
    CHECK(downs[3] == 0);

    /* 1 回で隣のキーまで滑った（指の数は同じ）：スワイプ */
    start();
    a = (keytap_finger_t){ 3, 630, 200 };
    CHECK(!step(&a, 1));
    a = (keytap_finger_t){ 4, 650, 200 };
    CHECK(step(&a, 1));
    CHECK(downs[3] == 0 && downs[4] == 0 && !is_held[4]);

    /* キーの外（上の Widget strip）へ滑った：キーの上の指は消えるが、画面の指の数は同じ */
    start();
    a = (keytap_finger_t){ 3, 500, 170 };
    CHECK(!step(&a, 1));
    now += 10;
    CHECK(keytap_update(NULL, 0, 1, now));
    CHECK(downs[3] == 0);

    /* 2 本の指で 2 つのキー：離した順に、それぞれ打つ */
    start();
    keytap_finger_t two[2] = { { 1, 200, 200 }, { 7, 1300, 200 } };
    CHECK(!step(two, 2));
    CHECK(is_held[1] && is_held[7]);
    CHECK(!step(&two[1], 1));       /* キー 1 の指を離した */
    CHECK(downs[1] == 1 && downs[7] == 0 && is_held[7]);
    CHECK(!none());
    CHECK(downs[7] == 1);
    for (int i = 0; i < 5; i++)
        CHECK(!none());
    CHECK(ups[1] == 1 && ups[7] == 1);

    /* 2 本のうち 1 本を動かす：どちらも打たずに、スワイプ */
    start();
    two[0] = (keytap_finger_t){ 1, 200, 200 };
    two[1] = (keytap_finger_t){ 7, 1300, 200 };
    CHECK(!step(two, 2));
    two[1].y += 60;
    CHECK(step(two, 2));
    CHECK(downs[1] == 0 && downs[7] == 0 && !is_held[1] && !is_held[7]);

    /* 続けて叩く：2 回打つ（前のぶんを離してから押す） */
    start();
    a = (keytap_finger_t){ 3, 500, 200 };
    CHECK(!step(&a, 1));
    CHECK(!none());
    CHECK(!step(&a, 1));
    CHECK(!none());
    CHECK(downs[3] == 2 && ups[3] == 1);
    for (int i = 0; i < 5; i++)
        CHECK(!none());
    CHECK(ups[3] == 2);

    /* 途中でやめる（タブを離れた）：載っていた指は打たず、打っている途中のキーは離す */
    start();
    a = (keytap_finger_t){ 3, 500, 200 };
    CHECK(!step(&a, 1));
    CHECK(!none());
    CHECK(is_down[3]);
    two[0] = (keytap_finger_t){ 5, 900, 200 };
    CHECK(!step(two, 1));
    keytap_reset();
    CHECK(!is_down[3] && !is_held[5] && downs[5] == 0);

    /* 動かさずに載せ続ける（長押し）：KEYTAP_HOLD_MS で押し、離すまで押したまま */
    start();
    a = (keytap_finger_t){ 3, 500, 200 };
    uint32_t t0 = now + 10;
    while (now + 10 < t0 + KEYTAP_HOLD_MS)
        CHECK(!step(&a, 1));
    CHECK(downs[3] == 0 && is_held[3]);
    CHECK(!step(&a, 1));
    CHECK(downs[3] == 1 && is_down[3] && !is_held[3]);
    for (int i = 0; i < 100; i++)       /* 1 秒載せたまま：押したまま、押し直さない */
        CHECK(!step(&a, 1));
    CHECK(downs[3] == 1 && ups[3] == 0 && is_down[3]);
    /* 長押しのあとは、指を動かしてもスワイプにしない */
    a.x += 100;
    CHECK(!step(&a, 1));
    CHECK(is_down[3]);
    /* 離したら離す。打ち直さない */
    CHECK(!none());
    CHECK(ups[3] == 1 && !is_down[3] && downs[3] == 1);
    for (int i = 0; i < 5; i++)
        CHECK(!none());
    CHECK(downs[3] == 1);

    /* 長押しの手前で動かした：スワイプ（押さない） */
    start();
    a = (keytap_finger_t){ 3, 500, 200 };
    for (int i = 0; i < 30; i++)
        CHECK(!step(&a, 1));
    a.y += 60;
    CHECK(step(&a, 1));
    CHECK(downs[3] == 0);

    /* 長押し中に、ほかの指でスワイプ：長押しのキーも離す */
    start();
    a = (keytap_finger_t){ 3, 500, 200 };
    for (int i = 0; i < KEYTAP_HOLD_MS / 10 + 2; i++)
        CHECK(!step(&a, 1));
    CHECK(is_down[3]);
    two[0] = a;
    two[1] = (keytap_finger_t){ 7, 1300, 200 };
    CHECK(!step(two, 2));
    two[1].x += 60;
    CHECK(step(two, 2));
    CHECK(!is_down[3] && ups[3] == 1 && downs[7] == 0);

    /* 32 番から後ろのキー（段を増やした Deck）も、ほかのキーと混ざらない */
    start();
    a = (keytap_finger_t){ 40, 500, 200 };
    CHECK(!step(&a, 1));
    CHECK(is_held[40] && !is_held[8]);
    CHECK(!none());
    CHECK(downs[40] == 1 && downs[8] == 0);

    if (failures) {
        fprintf(stderr, "keytap_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("keytap_test: ok\n");
    return 0;
}
