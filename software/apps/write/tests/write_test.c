/* skjar-write の中身のテスト：文書のバッファ、Markdown の解析、ローマ字かな、辞書、かな漢字変換。
 * 辞書は、このファイルの中の小さな見本を使う（SKK-JISYO は使わない） */
#include <stdio.h>
#include <string.h>

#include "../src/dict.h"
#include "../src/kkc.h"
#include "../src/markdown.h"
#include "../src/romaji.h"
#include "../src/text.h"

static int failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

static void check_str(const char *got, const char *want, int line)
{
    if (strcmp(got, want) != 0) {
        printf("FAIL line %d: got \"%s\", want \"%s\"\n", line, got, want);
        failures++;
    }
}
#define CHECK_STR(got, want) check_str((got), (want), __LINE__)

/* ---- 文書のバッファ ---- */

static void test_text(void)
{
    text_t t;
    size_t cur = 0;
    text_init(&t);
    CHECK(text_set(&t, "abc\r\ndef", 8));
    CHECK_STR(t.data, "abc\ndef");
    CHECK(!text_modified(&t));

    /* 続けて打った文字は、1 回で元に戻る */
    CHECK(text_replace(&t, 3, 0, "X", 1, 3, 4));
    CHECK(text_replace(&t, 4, 0, "Y", 1, 4, 5));
    CHECK_STR(t.data, "abcXY\ndef");
    CHECK(text_modified(&t));
    CHECK(text_undo(&t, &cur));
    CHECK_STR(t.data, "abc\ndef");
    CHECK(cur == 3);
    CHECK(!text_modified(&t));
    CHECK(text_redo(&t, &cur));
    CHECK_STR(t.data, "abcXY\ndef");
    CHECK(cur == 5);

    /* 区切ると、別々に戻る */
    text_break_undo(&t);
    CHECK(text_replace(&t, 5, 0, "Z", 1, 5, 6));
    CHECK(text_undo(&t, &cur));
    CHECK_STR(t.data, "abcXY\ndef");

    /* 消す・置き換える */
    CHECK(text_replace(&t, 0, 3, "あい", 6, 0, 6));
    CHECK_STR(t.data, "あいXY\ndef");
    CHECK(text_next(&t, 0) == 3);
    CHECK(text_prev(&t, 6) == 3);
    CHECK(text_line_end(&t, 0) == 8);
    CHECK(text_line_start(&t, 10) == 9);
    CHECK(text_count_chars(&t) == 7);
    CHECK(text_undo(&t, &cur));
    CHECK_STR(t.data, "abcXY\ndef");

    text_mark_saved(&t);
    CHECK(!text_modified(&t));
    CHECK(text_undo(&t, &cur));
    CHECK(text_modified(&t));
    CHECK(!text_replace(&t, 100, 0, "a", 1, 0, 0));
    text_free(&t);
}

/* ---- Markdown ---- */

static md_kind_t kind_of(const char *line)
{
    return md_classify(line, strlen(line), false).kind;
}

static void test_markdown(void)
{
    CHECK(md_task("- [ ] item", 10) == 3);
    CHECK(md_task("  * [X] a", 9) == 5);
    CHECK(md_task("- [x](url)", 10) == 0);
    CHECK(md_task("- [", 3) == 0);
    md_cell_t cells[MD_COLS];
    const char *row = "| 日本語 |  | 123 |";
    CHECK(md_cells(row, strlen(row), cells, false) == 3);
    CHECK(cells[0].end - cells[0].start == strlen("日本語"));
    CHECK(cells[1].end == cells[1].start);
    CHECK(md_cells("|:---|---:|", 11, cells, true) == 2);
    CHECK(md_cells("|--|---|", 8, cells, true) == 0);
    CHECK(md_cells("|a|b", 4, cells, false) == 0);
    CHECK(md_cells("||||||||||", 10, cells, false) == 0);
    CHECK(kind_of("# Title") == MD_H1);
    CHECK(kind_of("## Sub") == MD_H2);
    CHECK(kind_of("#### deep") == MD_H3);
    CHECK(kind_of("#hashtag") == MD_PARA);
    CHECK(kind_of("- item") == MD_BULLET);
    CHECK(kind_of("  * item") == MD_BULLET);
    CHECK(kind_of("12. item") == MD_NUMBER);
    CHECK(kind_of("> quote") == MD_QUOTE);
    CHECK(kind_of("---") == MD_RULE);
    CHECK(kind_of("```c") == MD_FENCE);
    CHECK(kind_of("plain -- text") == MD_PARA);
    CHECK(md_classify("# x", 3, true).kind == MD_CODE);
    CHECK(md_classify("  - item", 8, false).marker_len == 4);
    CHECK(md_classify("## Sub", 6, false).marker_len == 3);

    const char *s = "a **bold** `code` *it* x_y_z [t](u)";
    uint8_t st[64];
    md_inline(s, strlen(s), 0, st);
    CHECK(st[0] == 0);
    CHECK(st[2] == (MD_MARK | MD_BOLD));
    CHECK(st[4] == MD_BOLD);
    CHECK(st[9] == (MD_MARK | MD_BOLD));
    CHECK(st[11] == (MD_MARK | MD_CODESPAN));
    CHECK(st[12] == MD_CODESPAN);
    CHECK(st[19] == MD_ITALIC);
    CHECK(st[24] == 0);                 /* x_y_z の _ は飾りにしない */
    CHECK(st[29] == MD_MARK);
    CHECK(st[30] == MD_LINK);
    CHECK(st[33] == MD_MARK);

    /* 閉じていない記号は、ただの文字 */
    const char *open = "2 * 3 and **open";
    md_inline(open, strlen(open), 0, st);
    for (size_t i = 0; i < strlen(open); i++)
        CHECK(st[i] == 0);
}

/* ---- ローマ字かな ---- */

static void type_romaji(const char *keys, char *out, size_t out_size)
{
    romaji_t r;
    romaji_reset(&r);
    out[0] = '\0';
    char part[32];
    for (const char *k = keys; *k; k++) {
        romaji_feed(&r, *k, part, sizeof part);
        strncat(out, part, out_size - strlen(out) - 1);
    }
    romaji_flush(&r, part, sizeof part);
    strncat(out, part, out_size - strlen(out) - 1);
}

static void test_romaji(void)
{
    char out[200];
    type_romaji("konnnichiha", out, sizeof out);
    CHECK_STR(out, "こんにちは");
    type_romaji("kyouhagakkouniikimasu.", out, sizeof out);
    CHECK_STR(out, "きょうはがっこうにいきます。");
    type_romaji("shinbun", out, sizeof out);
    CHECK_STR(out, "しんぶん");
    type_romaji("kan'i", out, sizeof out);
    CHECK_STR(out, "かんい");
    type_romaji("ra-men,[tyottomatte]", out, sizeof out);
    CHECK_STR(out, "らーめん、「ちょっとまって」");
    type_romaji("fairu2ko", out, sizeof out);
    CHECK_STR(out, "ふぁいる2こ");
    type_romaji("xtuwwa", out, sizeof out);
    CHECK_STR(out, "っっわ");

    romaji_t r;
    romaji_reset(&r);
    char part[32];
    romaji_feed(&r, 's', part, sizeof part);
    romaji_feed(&r, 'h', part, sizeof part);
    CHECK_STR(r.pending, "sh");
    CHECK(romaji_backspace(&r));
    CHECK_STR(r.pending, "s");

    kana_to_katakana("らーめん2", strlen("らーめん2"), out, sizeof out);
    CHECK_STR(out, "ラーメン2");
    CHECK(kana_is_hiragana("らーめん", strlen("らーめん")));
    CHECK(!kana_is_hiragana("らーめん2", strlen("らーめん2")));
}

/* ---- 辞書と変換 ---- */

static const char sample_dict[] =
    ";; okuri-ari entries.\n"
    "かk /書/欠/\n"
    "かr /借/刈/\n"
    "たべr /食べ/\n"
    "たb /食/\n"
    "あたらs /新/\n"
    "よm /読/\n"
    "かu /買/\n"
    "いk /行/\n"
    "およg /泳/\n"
    "はg /剥/\n"
    ";; okuri-nasi entries.\n"
    "かんじ /漢字/感じ;feeling/幹事/(concat \"x\")/\n"
    "きょう /今日/京/\n"
    "てんき /天気/転機/\n"
    "はし /橋/箸/\n"
    "はい /灰/肺/\n"
    "かく /核/格/\n"
    "わたし /私/\n"
    "がっこう /学校/\n"
    "しごと /仕事/\n";

static const char *convert(kkc_t *k, const char *reading)
{
    static char out[400];
    kkc_convert(k, reading);
    kkc_result(k, out, sizeof out);
    return out;
}

static void test_kkc(void)
{
    dict_t *d = dict_from_text(sample_dict, strlen(sample_dict));
    CHECK(d != NULL);
    CHECK(dict_count(d) == 19);
    size_t len = 0;
    CHECK(dict_lookup(d, "かんじ", strlen("かんじ"), &len) != NULL);
    CHECK(dict_lookup(d, "かん", strlen("かん"), &len) == NULL);

    kkc_t k;
    kkc_init(&k, d);
    char out[400];

    /* 送りがなのない語、注釈と Lisp の式は落とす */
    CHECK_STR(convert(&k, "かんじ"), "漢字");
    CHECK(k.nseg == 1);
    CHECK(k.seg[0].count == 5);         /* 漢字 感じ 幹事 かんじ カンジ */
    kkc_select(&k, 1);
    kkc_result(&k, out, sizeof out);
    CHECK_STR(out, "感じ");
    kkc_select(&k, -2);
    kkc_result(&k, out, sizeof out);
    CHECK_STR(out, "カンジ");

    /* 送りがなのある語と、活用 */
    CHECK_STR(convert(&k, "かく"), "書く");
    CHECK_STR(convert(&k, "たべる"), "食べる");
    CHECK_STR(convert(&k, "たべます"), "食べます");
    CHECK_STR(convert(&k, "あたらしい"), "新しい");
    CHECK_STR(convert(&k, "あたらしかった"), "新しかった");
    CHECK_STR(convert(&k, "よんだ"), "読んだ");
    CHECK_STR(convert(&k, "かった"), "借った");     /* r が u より先。候補を送れば 買った */
    kkc_select(&k, 2);
    kkc_result(&k, out, sizeof out);
    CHECK_STR(out, "買った");
    CHECK_STR(convert(&k, "いった"), "行った");
    CHECK_STR(convert(&k, "およいだ"), "泳いだ");

    /* 文節に分ける。助詞と「です」はひらがな */
    CHECK_STR(convert(&k, "きょうはいいてんきです"), "今日はいい天気です");
    CHECK(k.nseg == 5);
    CHECK_STR(convert(&k, "わたしはがっこうにいく"), "私は学校に行く");
    CHECK_STR(convert(&k, "きょうはしごと"), "今日は仕事");
    /* でたらめな送りがなでは引かない（かr ＋ れは の 1 文節にしない。借れ｜は になる） */
    CHECK_STR(convert(&k, "かれは"), "借れは");
    CHECK(k.nseg == 2);
    /* 辞書にない字の続きは、1 つの文節 */
    convert(&k, "ぴよぴよです");
    CHECK(k.nseg == 2);
    kkc_select(&k, 1);
    kkc_result(&k, out, sizeof out);
    CHECK_STR(out, "ピヨピヨです");
    /* 記号と英数字は、そのまま */
    CHECK_STR(convert(&k, "きょう、ABCのしごと。"), "今日、ABCの仕事。");

    /* 文節を縮める・伸ばす */
    CHECK_STR(convert(&k, "はしごと"), "は仕事");
    CHECK(k.nseg == 2);                 /* は｜しごと */
    kkc_resize(&k, 1);                  /* はし｜ご｜と */
    kkc_result(&k, out, sizeof out);
    CHECK_STR(out, "橋ごと");
    CHECK(k.nseg == 3);
    kkc_resize(&k, -1);
    kkc_result(&k, out, sizeof out);
    CHECK_STR(out, "は仕事");
    kkc_focus(&k, 1);
    CHECK(k.focus == 1);
    kkc_focus(&k, 1);
    CHECK(k.focus == 1);
    kkc_focus(&k, -1);
    kkc_resize(&k, -1);                 /* 1 文字より短くはならない */
    CHECK(k.seg[0].len == 3);

    /* 選んだ候補を覚える */
    convert(&k, "かんじ");
    kkc_pick(&k, 2);
    kkc_commit(&k);
    CHECK_STR(convert(&k, "かんじ"), "幹事");
    CHECK(k.learn_dirty);

    /* 辞書がなくても、かなとカタカナは出る */
    kkc_t plain;
    kkc_init(&plain, NULL);
    CHECK_STR(convert(&plain, "かんじ"), "かんじ");
    kkc_select(&plain, 1);
    kkc_result(&plain, out, sizeof out);
    CHECK_STR(out, "カンジ");
    kkc_free(&plain);

    kkc_free(&k);
    dict_free(d);
}

int main(void)
{
    test_text();
    test_markdown();
    test_romaji();
    test_kkc();
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("write_test: ok\n");
    return 0;
}
