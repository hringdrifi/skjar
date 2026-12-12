#include "markdown.h"

#include <string.h>

static bool is_rule(const char *s, size_t len)
{
    char c = 0;
    int n = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == ' ' || s[i] == '\t')
            continue;
        if (s[i] != '-' && s[i] != '*' && s[i] != '_')
            return false;
        if (c && s[i] != c)
            return false;
        c = s[i];
        n++;
    }
    return n >= 3;
}

md_line_t md_classify(const char *line, size_t len, bool in_code)
{
    md_line_t r = { MD_PARA, 0, 0 };
    size_t i = 0;
    while (i < len && line[i] == ' ')
        i++;
    r.indent = (int)i;
    const char *s = line + i;
    size_t n = len - i;

    if (n >= 3 && (strncmp(s, "```", 3) == 0 || strncmp(s, "~~~", 3) == 0)) {
        r.kind = MD_FENCE;
        return r;
    }
    if (in_code) {
        r.kind = MD_CODE;
        return r;
    }
    if (n >= 1 && s[0] == '#') {
        size_t h = 0;
        while (h < n && s[h] == '#')
            h++;
        if (h <= 6 && (h == n || s[h] == ' ')) {
            r.kind = h == 1 ? MD_H1 : h == 2 ? MD_H2 : MD_H3;
            r.marker_len = (int)(i + h + (h < n ? 1 : 0));
            return r;
        }
    }
    if (is_rule(s, n)) {
        r.kind = MD_RULE;
        return r;
    }
    if (n >= 2 && (s[0] == '-' || s[0] == '*' || s[0] == '+') && s[1] == ' ') {
        r.kind = MD_BULLET;
        r.marker_len = (int)(i + 2);
        return r;
    }
    if (n >= 1 && s[0] == '>') {
        r.kind = MD_QUOTE;
        r.marker_len = (int)(i + 1 + (n >= 2 && s[1] == ' ' ? 1 : 0));
        return r;
    }
    size_t d = 0;
    while (d < n && d < 9 && s[d] >= '0' && s[d] <= '9')
        d++;
    if (d > 0 && d + 1 < n && (s[d] == '.' || s[d] == ')') && s[d + 1] == ' ') {
        r.kind = MD_NUMBER;
        r.marker_len = (int)(i + d + 2);
        return r;
    }
    return r;
}

/* s[at..] から、同じ行の中で pat を探す。なければ len */
static size_t find(const char *s, size_t len, size_t at, const char *pat, size_t pat_len)
{
    for (size_t i = at; i + pat_len <= len; i++) {
        if (memcmp(s + i, pat, pat_len) == 0)
            return i;
    }
    return len;
}

static void fill(uint8_t *style, size_t from, size_t to, uint8_t bits)
{
    for (size_t i = from; i < to; i++)
        style[i] |= bits;
}

/* 開く記号 open（open_len バイト）が at にあるとき、閉じる記号までを bits で塗る。塗れたら閉じた次の位置 */
static size_t span(const char *s, size_t len, size_t at, size_t mark_len, uint8_t bits, uint8_t *style)
{
    size_t body = at + mark_len;
    if (body >= len || s[body] == ' ')
        return 0;
    size_t close = find(s, len, body + 1, s + at, mark_len);
    if (close >= len || s[close - 1] == ' ')
        return 0;
    fill(style, at, body, MD_MARK | bits);
    fill(style, body, close, bits);
    fill(style, close, close + mark_len, MD_MARK | bits);
    return close + mark_len;
}

void md_inline(const char *s, size_t len, size_t from, uint8_t *style)
{
    memset(style, 0, len);
    size_t i = from;
    while (i < len) {
        char c = s[i];
        size_t next = 0;
        if (c == '\\' && i + 1 < len) {
            style[i] |= MD_MARK;
            i += 2;
            continue;
        }
        if (c == '`') {
            size_t close = find(s, len, i + 1, "`", 1);
            if (close < len) {
                fill(style, i, close + 1, MD_CODESPAN);
                style[i] |= MD_MARK;
                style[close] |= MD_MARK;
                i = close + 1;
                continue;
            }
        } else if ((c == '*' || c == '_') && i + 1 < len && s[i + 1] == c) {
            next = span(s, len, i, 2, MD_BOLD, style);
        } else if (c == '*' || c == '_') {
            /* 単語の中の _（snake_case）は飾りにしない */
            bool inside_word = c == '_' && i > from && (unsigned char)s[i - 1] > ' ' && s[i - 1] != '_' &&
                               (unsigned char)s[i - 1] < 0x80;
            if (!inside_word)
                next = span(s, len, i, 1, MD_ITALIC, style);
        } else if (c == '~' && i + 1 < len && s[i + 1] == '~') {
            next = span(s, len, i, 2, MD_STRIKE, style);
        } else if (c == '[') {
            size_t mid = find(s, len, i + 1, "](", 2);
            size_t end = mid < len ? find(s, len, mid + 2, ")", 1) : len;
            if (mid < len && end < len && mid > i + 1) {
                style[i] |= MD_MARK;
                fill(style, i + 1, mid, MD_LINK);
                fill(style, mid, end + 1, MD_MARK);
                i = end + 1;
                continue;
            }
        }
        if (next) {
            /* 太字の中の斜体などは見ない（外側の飾りだけ） */
            i = next;
            continue;
        }
        i++;
    }
}

size_t md_task(const char *s, size_t n)
{
    md_line_t m = md_classify(s, n, false);
    size_t i = (size_t)m.marker_len;
    if (m.kind != MD_BULLET || n < i + 3 || s[i] != '[' || s[i + 2] != ']' ||
        (n > i + 3 && s[i + 3] != ' '))
        return 0;
    return s[i + 1] == ' ' || s[i + 1] == 'x' || s[i + 1] == 'X' ? i + 1 : 0;
}

/* 両端に | のある行だけを扱う。エスケープやコードを含む行は原文で表示する。 */
int md_cells(const char *s, size_t n, md_cell_t cells[MD_COLS], bool separator)
{
    while (n && s[n - 1] == ' ')
        n--;
    if (n < 3 || s[0] != '|' || s[n - 1] != '|' || memchr(s, '\\', n) || memchr(s, '`', n))
        return 0;
    int count = 0;
    for (size_t start = 1, i = 1; i < n; i++) {
        if (s[i] != '|')
            continue;
        if (count == MD_COLS)
            return 0;
        size_t a = start, b = i;
        while (a < b && s[a] == ' ') a++;
        while (b > a && s[b - 1] == ' ') b--;
        if (separator) {
            if (a < b && s[a] == ':') a++;
            if (b > a && s[b - 1] == ':') b--;
            if (b - a < 3)
                return 0;
            for (size_t j = a; j < b; j++)
                if (s[j] != '-') return 0;
        }
        cells[count++] = (md_cell_t){a, b};
        start = i + 1;
    }
    return count;
}
