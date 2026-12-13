/* vt.c のテスト：バイト列を読ませて、セルとカーソルを確かめる */
#include <stdio.h>
#include <string.h>

#include "../src/vt.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static char replies[256];

static void on_reply(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    strncat(replies, data, len < sizeof replies - strlen(replies) - 1 ? len : sizeof replies - strlen(replies) - 1);
}

static void put(vt_t *vt, const char *s)
{
    vt_write(vt, s, strlen(s));
}

/* 行 y の字を ASCII で（全角は '#'、右半分は飛ばす） */
static const char *text(vt_t *vt, int y)
{
    static char buf[256];
    const vt_cell_t *l = vt_line(vt, y);
    int n = 0;
    for (int x = 0; l && x < vt_cols(vt); x++) {
        uint32_t cp = VT_CP(l[x].ch);
        if (VT_ATTRS(l[x].ch) & VT_ATTR_TAIL)
            continue;
        buf[n++] = cp < 0x80 ? (char)cp : '#';
    }
    while (n > 0 && buf[n - 1] == ' ')
        n--;
    buf[n] = '\0';
    return buf;
}

static void cursor_at(vt_t *vt, int x, int y, int line)
{
    int cx, cy;
    bool vis;
    vt_cursor(vt, &cx, &cy, &vis);
    if (cx != x || cy != y) {
        fprintf(stderr, "%s:%d: cursor at %d,%d, expected %d,%d\n", __FILE__, line, cx, cy, x, y);
        failures++;
    }
}
#define CURSOR(vt, x, y) cursor_at(vt, x, y, __LINE__)

static void test_text_and_wrap(void)
{
    vt_t *vt = vt_new(10, 3, 100, NULL, NULL);
    put(vt, "hello\r\nworld");
    CHECK(strcmp(text(vt, 0), "hello") == 0);
    CHECK(strcmp(text(vt, 1), "world") == 0);
    CURSOR(vt, 5, 1);
    /* 右端に書いても、次の字までは折り返さない */
    put(vt, "\r\n0123456789");
    CURSOR(vt, 9, 2);
    put(vt, "A");
    /* 折り返して 1 行流れた */
    CHECK(strcmp(text(vt, 0), "world") == 0);
    CHECK(strcmp(text(vt, 1), "0123456789") == 0);
    CHECK(strcmp(text(vt, 2), "A") == 0);
    CHECK(vt_scrollback_count(vt) == 1);
    CHECK(strcmp(text(vt, -1), "hello") == 0);
    vt_free(vt);
}

static void test_wide(void)
{
    vt_t *vt = vt_new(6, 2, 0, NULL, NULL);
    put(vt, "a日本");     /* 1 + 2 + 2 = 5 セル */
    CURSOR(vt, 5, 0);
    const vt_cell_t *l = vt_line(vt, 0);
    CHECK(VT_CP(l[1].ch) == 0x65E5 && (VT_ATTRS(l[1].ch) & VT_ATTR_WIDE));
    CHECK(VT_ATTRS(l[2].ch) & VT_ATTR_TAIL);
    /* 右端の 1 セルに全角の字は入らない：次の行へ */
    put(vt, "語");
    CHECK(strcmp(text(vt, 0), "a##") == 0);
    CHECK(VT_CP(vt_line(vt, 1)[0].ch) == 0x8A9E);
    CURSOR(vt, 2, 1);
    /* 全角の字の右半分に書くと、左半分も消える */
    put(vt, "\x1b[1;3HX");
    l = vt_line(vt, 0);
    CHECK(VT_CP(l[1].ch) == ' ' && !(VT_ATTRS(l[1].ch) & VT_ATTR_WIDE));
    CHECK(VT_CP(l[2].ch) == 'X');
    CHECK(vt_wcwidth('A') == 1 && vt_wcwidth(0x3042) == 2 && vt_wcwidth(0xFF71) == 1 && vt_wcwidth(0x0301) == 0);
    vt_free(vt);
}

static void test_cursor_and_erase(void)
{
    vt_t *vt = vt_new(10, 4, 0, on_reply, NULL);
    put(vt, "abcdefghij\r\nklmnopqrst");
    put(vt, "\x1b[1;4H");
    CURSOR(vt, 3, 0);
    put(vt, "\x1b[K");
    CHECK(strcmp(text(vt, 0), "abc") == 0);
    put(vt, "\x1b[2;3H\x1b[1K");
    CHECK(strcmp(text(vt, 1), "   nopqrst") == 0);
    put(vt, "\x1b[2;1H\x1b[2P");
    CHECK(strcmp(text(vt, 1), " nopqrst") == 0);
    put(vt, "\x1b[3@");
    CHECK(strcmp(text(vt, 1), "    nopqrs") == 0);
    put(vt, "\x1b[5;5H");       /* 画面の外：端で止まる */
    CURSOR(vt, 4, 3);
    replies[0] = '\0';
    put(vt, "\x1b[6n");
    CHECK(strcmp(replies, "\x1b[4;5R") == 0);
    put(vt, "\x1b[2J");
    CHECK(text(vt, 0)[0] == '\0' && text(vt, 1)[0] == '\0');
    vt_free(vt);
}

static void test_scroll_region(void)
{
    vt_t *vt = vt_new(5, 5, 10, NULL, NULL);
    put(vt, "1\r\n2\r\n3\r\n4\r\n5");
    put(vt, "\x1b[2;4r");       /* 2〜4 行目だけ動く */
    CURSOR(vt, 0, 0);
    put(vt, "\x1b[4;1H\n");     /* 範囲の下端で改行 */
    CHECK(strcmp(text(vt, 0), "1") == 0);
    CHECK(strcmp(text(vt, 1), "3") == 0);
    CHECK(strcmp(text(vt, 2), "4") == 0);
    CHECK(text(vt, 3)[0] == '\0');
    CHECK(strcmp(text(vt, 4), "5") == 0);
    CHECK(vt_scrollback_count(vt) == 0);   /* 範囲の中のスクロールは、流れた行に入れない */
    put(vt, "\x1b[2;1H\x1bM");             /* 範囲の上端で逆改行 */
    CHECK(text(vt, 1)[0] == '\0');
    CHECK(strcmp(text(vt, 2), "3") == 0);
    put(vt, "\x1b[2;1H\x1b[L");
    CHECK(text(vt, 1)[0] == '\0' && text(vt, 2)[0] == '\0' && strcmp(text(vt, 3), "3") == 0);
    put(vt, "\x1b[M");
    CHECK(text(vt, 1)[0] == '\0' && strcmp(text(vt, 2), "3") == 0);
    vt_free(vt);
}

static void test_alt_screen(void)
{
    vt_t *vt = vt_new(8, 3, 10, NULL, NULL);
    put(vt, "shell");
    put(vt, "\x1b[?1049h");
    CHECK(vt_alt_screen(vt));
    CHECK(text(vt, 0)[0] == '\0');
    put(vt, "vim\r\n\r\n\r\n\r\n");
    CHECK(vt_scrollback_count(vt) == 0);   /* もう 1 つの画面の行は残さない */
    put(vt, "\x1b[?1049l");
    CHECK(!vt_alt_screen(vt));
    CHECK(strcmp(text(vt, 0), "shell") == 0);
    CURSOR(vt, 5, 0);
    vt_free(vt);
}

static void test_sgr(void)
{
    vt_t *vt = vt_new(10, 1, 0, NULL, NULL);
    put(vt, "\x1b[1;31ma\x1b[38;5;200;48;2;1;2;3mb\x1b[38:2::10:20:30mc\x1b[0;7md\x1b[39;49;27me");
    const vt_cell_t *l = vt_line(vt, 0);
    CHECK((VT_ATTRS(l[0].ch) & VT_ATTR_BOLD) && l[0].fg == VT_COLOR_INDEX(1));
    CHECK(l[1].fg == VT_COLOR_INDEX(200) && l[1].bg == VT_COLOR_RGB(1, 2, 3));
    CHECK(l[2].fg == VT_COLOR_RGB(10, 20, 30) && l[2].bg == VT_COLOR_RGB(1, 2, 3));
    CHECK((VT_ATTRS(l[3].ch) & VT_ATTR_INVERSE) && !(VT_ATTRS(l[3].ch) & VT_ATTR_BOLD) && l[3].fg == VT_COLOR_DEFAULT);
    CHECK(VT_ATTRS(l[4].ch) == 0 && l[4].fg == VT_COLOR_DEFAULT);
    vt_free(vt);
}

static void test_strings_and_charset(void)
{
    vt_t *vt = vt_new(10, 1, 0, NULL, NULL);
    put(vt, "\x1b]0;タイトル\x07" "a\x1b]2;x\x1b\\b\x1bP1$r\x1b\\c");
    CHECK(strcmp(vt_title(vt), "x") == 0);
    CHECK(strcmp(text(vt, 0), "abc") == 0);
    put(vt, "\x1b(0qx\x1b(Bq");
    const vt_cell_t *l = vt_line(vt, 0);
    CHECK(VT_CP(l[3].ch) == 0x2500 && VT_CP(l[4].ch) == 0x2502 && VT_CP(l[5].ch) == 'q');
    /* UTF-8 を途中で切って渡しても読める */
    vt_write(vt, "\xE3\x81", 2);
    vt_write(vt, "\x82", 1);
    CHECK(VT_CP(l[6].ch) == 0x3042);
    vt_free(vt);
}

static void test_keys(void)
{
    vt_t *vt = vt_new(10, 1, 0, NULL, NULL);
    char out[16];
    size_t n = vt_encode_key(vt, 'c', VT_MOD_CTRL, out);
    CHECK(n == 1 && out[0] == 3);
    n = vt_encode_key(vt, VT_KEY_UP, 0, out);
    CHECK(n == 3 && memcmp(out, "\x1b[A", 3) == 0);
    put(vt, "\x1b[?1h");        /* カーソルのキーをアプリのモードに（vim、less） */
    n = vt_encode_key(vt, VT_KEY_UP, 0, out);
    CHECK(n == 3 && memcmp(out, "\x1bOA", 3) == 0);
    n = vt_encode_key(vt, VT_KEY_RIGHT, VT_MOD_CTRL, out);
    CHECK(n == 6 && memcmp(out, "\x1b[1;5C", 6) == 0);
    n = vt_encode_key(vt, VT_KEY_PGDN, 0, out);
    CHECK(n == 4 && memcmp(out, "\x1b[6~", 4) == 0);
    n = vt_encode_key(vt, VT_KEY_BACKSPACE, 0, out);
    CHECK(n == 1 && out[0] == 0x7F);
    n = vt_encode_key(vt, VT_KEY_ENTER, 0, out);
    CHECK(n == 1 && out[0] == '\r');
    n = vt_encode_key(vt, VT_KEY_TAB, VT_MOD_SHIFT, out);
    CHECK(n == 3 && memcmp(out, "\x1b[Z", 3) == 0);
    n = vt_encode_key(vt, 0x3042, 0, out);
    CHECK(n == 3 && memcmp(out, "\xE3\x81\x82", 3) == 0);
    vt_free(vt);
}

int main(void)
{
    test_text_and_wrap();
    test_wide();
    test_cursor_and_erase();
    test_scroll_region();
    test_alt_screen();
    test_sgr();
    test_strings_and_charset();
    test_keys();
    if (failures) {
        fprintf(stderr, "vt-test: %d failure(s)\n", failures);
        return 1;
    }
    printf("vt-test: ok\n");
    return 0;
}
