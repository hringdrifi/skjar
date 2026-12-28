/* 点と見出しのテスト（road.c） */
#include "../src/road.h"

#include <stdio.h>
#include <string.h>

static int failed;

static void same(const char *what, const char *got, const char *want)
{
    if (strcmp(got, want) != 0) {
        printf("FAIL %s: got \"%s\", want \"%s\"\n", what, got, want);
        failed++;
    }
}

static void check(const char *what, bool ok)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        failed++;
    }
}

static void sentence(const char *text, const char *want)
{
    char out[200];
    road_first_sentence(text, out, sizeof out);
    same(text, out, want);
}

static void heading(const char *what, const char *want)
{
    char out[200];
    road_heading(road_last(), out, sizeof out);
    same(what, out, want);
}

int main(void)
{
    sentence("生の値を出していたためです。次に直します。", "生の値を出していたためです");
    sentence("はい。\n\n## 結果\n本文", "結果");
    sentence("了解です。直しました。", "直しました");
    sentence("- **太字** と `code` です\n", "太字 と code です");
    sentence("1. 最初の手順", "最初の手順");
    sentence("```c\nint x;\n```\nこの 1 行です。", "この 1 行です");
    sentence("Fixed tune_view.c now. More.", "Fixed tune_view.c now");
    sentence("3 つ見つかりました", "3 つ見つかりました");
    sentence("```\nint x;", "");
    sentence("", "");

    char tiny[8];
    road_first_sentence("あいうえお", tiny, sizeof tiny);
    same("cut", tiny, "あい");

    check("no point yet", road_last() == NULL);
    road_text("ignored");
    check("begin", road_begin("なぜ？"));
    heading("working", "作業中");
    road_text("調べます。");
    road_text_end();
    road_text("生の値を");
    road_text("出していたためです。");
    road_end(ROAD_DONE);
    same("answer", road_last()->answer, "調べます。\n\n生の値を出していたためです。");
    heading("last block", "生の値を出していたためです");

    road_begin("直された答え");
    road_text("調べます。");
    road_text_clear();
    road_text("調べました。");
    road_text_end();
    road_text("針は動きます。");
    road_end(ROAD_DONE);
    same("replaced", road_last()->answer, "調べました。\n\n針は動きます。");
    heading("replaced heading", "針は動きます");

    road_begin("テストして");
    road_command("ctest\n--verbose", true);
    road_end(ROAD_DONE);
    heading("command", "ctest  OK");

    road_begin("直して");
    road_edit("C:\\src\\tune_view.c", 8, 2, true);
    road_edit("src/tune_view.c", 1, 0, true);
    road_command("ctest", false);
    road_end(ROAD_DONE);
    heading("one file", "tune_view.c  +9 -2");
    check("marks", road_last()->marks == 3 && !road_last()->mark_ok[2]);

    road_begin("もっと");
    road_edit("a.c", 1, 1, true);
    road_edit("b.c", 2, 0, true);
    road_end(ROAD_DONE);
    heading("two files", "2 ファイル  +3 -1");
    road_end(ROAD_STOPPED);
    heading("stopped", "中断");
    road_end(ROAD_FAILED);
    heading("failed", "失敗");

    for (int i = 0; i < 20; i++)
        road_command("x", true);
    check("marks are capped", road_last()->marks == ROAD_MARKS_MAX);
    for (int i = 0; i < ROAD_POINTS_MAX + 5; i++)
        road_begin(i == ROAD_POINTS_MAX + 4 ? "last" : "x");
    road_request("no");
    same("typed request kept", road_last()->request, "last");
    road_at(3)->spoken = true;
    road_request("声の文字");
    same("spoken request replaced", road_at(3)->request, "声の文字");
    same("newer request kept", road_last()->request, "last");
    check("points are capped", road_count() == ROAD_POINTS_MAX);
    same("newest kept", road_last()->request, "last");
    check("full", !road_insert("x", "", false));
    road_clear();
    check("clear", road_count() == 0);
    road_begin("now");
    check("insert", road_insert("b", "前置き。\x1e結論です。続き。", true) && road_insert("a", "", false));
    check("order", road_count() == 3 && road_at(1)->spoken && !road_at(0)->spoken);
    same("oldest first", road_at(0)->request, "a");
    same("newest last", road_last()->request, "now");
    same("blocks", road_at(1)->answer, "前置き。\n\n結論です。続き。");
    char head[200];
    road_heading(road_at(1), head, sizeof head);
    same("past heading", head, "結論です");
    road_clear();

    printf(failed ? "road: %d failed\n" : "road: ok\n", failed);
    return failed ? 1 : 0;
}
