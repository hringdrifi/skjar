/* typetest.c（打鍵練習の中身）のテスト（LVGL を使わない） */
#include <stdio.h>
#include <string.h>

#include "../src/typetest.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static typetest_t t, u;

int main(void)
{
    /* 文章：小文字と空白だけ、空白は続かない、端に空白がない。seed が同じなら同じ文章 */
    typetest_reset(&t, 30, 1234);
    typetest_reset(&u, 30, 1234);
    CHECK(t.len > 3000 && t.len < TYPETEST_TEXT_MAX);
    CHECK(strcmp(t.text, u.text) == 0);
    CHECK(t.text[0] != ' ' && t.text[t.len - 1] != ' ');
    for (int i = 0; i < t.len; i++) {
        CHECK((t.text[i] >= 'a' && t.text[i] <= 'z') || t.text[i] == ' ');
        CHECK(!(t.text[i] == ' ' && t.text[i + 1] == ' '));
    }
    typetest_reset(&u, 30, 99);
    CHECK(strcmp(t.text, u.text) != 0);
    typetest_reset(&u, 30, 0);      /* seed 0 でも文章ができる */
    CHECK(u.len > 3000);

    /* 始める前：時計は動かない */
    typetest_tick(&t, 100000);
    CHECK(!t.started && !t.finished);
    CHECK(typetest_time_left_ms(&t, 100000) == 30000);
    typetest_backspace(&t);         /* 先頭では何も起きない */
    CHECK(t.pos == 0);

    /* 30 秒で 150 文字を正しく打つ：60 WPM、100% */
    for (int i = 0; i < 150; i++)
        typetest_char(&t, t.text[i], 1000 + (uint32_t)i * 200);
    CHECK(t.started && t.start_ms == 1000);
    CHECK(typetest_time_left_ms(&t, 1000 + 10000) == 20000);
    typetest_tick(&t, 1000 + 29999);
    CHECK(!t.finished);
    typetest_tick(&t, 1000 + 30000);
    CHECK(t.finished);
    typetest_result_t r;
    typetest_result(&t, 999999, &r);    /* 終わったあとは、いつ聞いても同じ */
    CHECK(r.elapsed_ms == 30000);
    CHECK(r.correct == 150 && r.wrong == 0);
    CHECK(r.wpm == 60 && r.raw_wpm == 60 && r.accuracy == 100);
    CHECK(typetest_time_left_ms(&t, 999999) == 0);

    /* 終わったあとの打鍵は数えない */
    typetest_char(&t, 'x', 999999);
    typetest_backspace(&t);
    CHECK(t.pos == 150 && t.keystrokes == 150);

    /* 間違いと打ち直し：10 文字のうち 2 つ間違え、1 つだけ直す */
    typetest_reset(&t, 15, 7);
    uint32_t now = 500;
    for (int i = 0; i < 4; i++)
        typetest_char(&t, t.text[i], now += 100);
    typetest_char(&t, '!', now += 100);             /* 4 文字目を間違える */
    CHECK(t.mark[4] == TYPETEST_WRONG && t.pos == 5);
    typetest_backspace(&t);
    CHECK(t.mark[4] == TYPETEST_UNTYPED && t.pos == 4);
    typetest_char(&t, t.text[4], now += 100);       /* 直す */
    typetest_char(&t, '!', now += 100);             /* 5 文字目は間違えたまま */
    for (int i = 6; i < 10; i++)
        typetest_char(&t, t.text[i], now += 100);
    typetest_result(&t, 600 + 6000, &r);            /* 最初の 1 打（600）から 6 秒 */
    CHECK(r.correct == 9 && r.wrong == 1);
    CHECK(t.keystrokes == 11 && t.wrong_keystrokes == 2);
    CHECK(r.accuracy == 82);                        /* 9 / 11 */
    CHECK(r.wpm == 18 && r.raw_wpm == 20);          /* 9 と 10 文字 ÷ 5 ÷ 0.1 分 */

    /* 時間を過ぎてから届いた 1 打は数えず、そこで終わる */
    typetest_char(&t, 'x', 600 + 15000);
    CHECK(t.finished && t.pos == 10 && t.end_ms == 600 + 15000);

    /* 文字でないものは無視する */
    typetest_reset(&t, 15, 7);
    typetest_char(&t, '\n', 100);
    typetest_char(&t, 0x7F, 100);
    CHECK(!t.started && t.pos == 0);

    /* 文章を打ち切ったら、時間の前でも終わる */
    for (int i = 0; i < t.len; i++)
        typetest_char(&t, t.text[i], 100);
    CHECK(t.finished && t.pos == t.len);

    if (failures == 0)
        printf("typetest_test: ok\n");
    return failures ? 1 : 0;
}
