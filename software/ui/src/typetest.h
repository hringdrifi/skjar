/*
 * 打鍵練習の中身（LVGL を使わない。画面は practice.c）。
 *
 * 決まった時間（15 / 30 / 60 / 120 秒）、並んだ英単語を打つ。最初の 1 打で時計が動き出す。
 * 1 打で 1 文字進む（間違えても進む）。Backspace で 1 文字戻って打ち直せる。
 *   WPM      ：打ち終えたときに合っている文字の数 ÷ 5 ÷ 分（直した文字は合っている数に入る）
 *   Raw      ：打った文字の数（間違いも含む）÷ 5 ÷ 分
 *   Accuracy ：合っていた打鍵 ÷ すべての打鍵（あとで直しても、間違えた打鍵は数える）
 */
#ifndef SKJAR_TYPETEST_H
#define SKJAR_TYPETEST_H

#include <stdbool.h>
#include <stdint.h>

/* 120 秒を 300 WPM で打っても 3000 文字。文章を打ち切ったら、時間の前でも終わる */
#define TYPETEST_TEXT_MAX 4096

typedef enum {
    TYPETEST_UNTYPED = 0,
    TYPETEST_CORRECT,
    TYPETEST_WRONG,
} typetest_mark_t;

typedef struct {
    char text[TYPETEST_TEXT_MAX];       /* 打つ文章（小文字の英単語を空白 1 つで区切る） */
    uint8_t mark[TYPETEST_TEXT_MAX];    /* 文字ごとの結果（typetest_mark_t） */
    int len;                            /* 文章の長さ */
    int pos;                            /* 次に打つ文字 */
    int duration_ms;
    bool started, finished;
    uint32_t start_ms, end_ms;
    int keystrokes;                     /* 文字を打った回数（Backspace は数えない） */
    int wrong_keystrokes;
} typetest_t;

typedef struct {
    int wpm;            /* 四捨五入 */
    int raw_wpm;
    int accuracy;       /* %。まだ打っていなければ 100 */
    int correct;        /* いま合っている文字の数 */
    int wrong;          /* いま間違っている文字の数 */
    int elapsed_ms;
} typetest_result_t;

/* 新しい文章を作って、最初に戻す。seed が同じなら同じ文章になる */
void typetest_reset(typetest_t *t, int duration_s, uint32_t seed);

/* 文字を打った（0x20〜0x7E）。終わったあとは何もしない */
void typetest_char(typetest_t *t, char c, uint32_t now_ms);
void typetest_backspace(typetest_t *t);

/* 時間が来たら終える。定期的に呼ぶ */
void typetest_tick(typetest_t *t, uint32_t now_ms);

/* 残り時間（ms）。始める前は duration_ms、終わったら 0 */
int typetest_time_left_ms(const typetest_t *t, uint32_t now_ms);

/* いまの（終わっていれば、終わったときの）成績 */
void typetest_result(const typetest_t *t, uint32_t now_ms, typetest_result_t *out);

#endif /* SKJAR_TYPETEST_H */
