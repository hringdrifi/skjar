#include "road.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static road_point_t points[ROAD_POINTS_MAX];
static int count;

static char *copy_text(const char *text)
{
    size_t len = strlen(text);
    char *copy = malloc(len + 1);
    if (copy)
        memcpy(copy, text, len + 1);
    return copy;
}

/* 収まる分だけ写す。UTF-8 の途中では切らない */
static void copy_cut(char *out, size_t size, const char *text, size_t len)
{
    if (size == 0)
        return;
    if (len > size - 1) {
        len = size - 1;
        while (len > 0 && ((unsigned char)text[len] & 0xC0) == 0x80)
            len--;
    }
    memcpy(out, text, len);
    out[len] = '\0';
}

static void free_point(road_point_t *p)
{
    free(p->request);
    free(p->answer);
    memset(p, 0, sizeof *p);
}

void road_clear(void)
{
    for (int i = 0; i < count; i++)
        free_point(&points[i]);
    count = 0;
}

int road_count(void)
{
    return count;
}

road_point_t *road_at(int index)
{
    return index >= 0 && index < count ? &points[index] : NULL;
}

road_point_t *road_last(void)
{
    return road_at(count - 1);
}

bool road_begin(const char *request)
{
    char *copy = copy_text(request);
    if (!copy)
        return false;
    if (count == ROAD_POINTS_MAX) {
        free_point(&points[0]);
        memmove(&points[0], &points[1], (ROAD_POINTS_MAX - 1) * sizeof points[0]);
        count--;
    }
    memset(&points[count], 0, sizeof points[count]);
    points[count].request = copy;
    count++;
    return true;
}

void road_spoken(void)
{
    if (count > 0)
        points[count - 1].spoken = true;
}

void road_request(const char *request)
{
    int i = count - 1;
    while (i >= 0 && !points[i].spoken)
        i--;
    road_point_t *p = i >= 0 ? &points[i] : NULL;
    char *copy = p ? copy_text(request) : NULL;
    if (!copy)
        return;
    free(p->request);
    p->request = copy;
}

static void append(road_point_t *p, const char *text)
{
    size_t add = strlen(text);
    if (p->answer_len + add + 1 > p->answer_cap) {
        size_t cap = p->answer_cap ? p->answer_cap : 1024;
        while (cap < p->answer_len + add + 1)
            cap *= 2;
        char *grown = realloc(p->answer, cap);
        if (!grown)
            return;
        p->answer = grown;
        p->answer_cap = cap;
    }
    memcpy(p->answer + p->answer_len, text, add + 1);
    p->answer_len += add;
}

static void add_text(road_point_t *p, const char *delta)
{
    if (!p || !*delta)
        return;
    if (!p->block_open) {
        if (p->answer_len > 0)
            append(p, "\n\n");
        p->last_block = p->answer_len;
        p->block_open = true;
    }
    append(p, delta);
}

void road_text(const char *delta)
{
    add_text(road_last(), delta);
}

bool road_insert(const char *request, const char *answer, bool spoken)
{
    if (count == ROAD_POINTS_MAX)
        return false;
    char *copy = copy_text(request), *text = copy_text(answer);
    if (!copy || !text) {
        free(copy);
        free(text);
        return false;
    }
    memmove(&points[1], &points[0], (size_t)count * sizeof points[0]);
    count++;
    road_point_t *p = &points[0];
    memset(p, 0, sizeof *p);
    p->request = copy;
    p->spoken = spoken;
    p->state = ROAD_DONE;
    for (char *s = text; s;) {
        char *next = strchr(s, '\x1e');
        if (next)
            *next++ = '\0';
        add_text(p, s);
        p->block_open = false;
        s = next;
    }
    free(text);
    return true;
}

void road_text_clear(void)
{
    road_point_t *p = road_last();
    if (!p)
        return;
    if (p->answer)
        p->answer[0] = '\0';
    p->answer_len = p->last_block = 0;
    p->block_open = false;
}

void road_text_end(void)
{
    road_point_t *p = road_last();
    if (p)
        p->block_open = false;
}

static void add_mark(road_point_t *p, bool ok)
{
    if (p->marks == ROAD_MARKS_MAX) {
        memmove(&p->mark_ok[0], &p->mark_ok[1], (ROAD_MARKS_MAX - 1) * sizeof p->mark_ok[0]);
        p->marks--;
    }
    p->mark_ok[p->marks++] = ok;
}

static const char *base_name(const char *path)
{
    const char *base = path;
    for (const char *c = path; *c; c++)
        if ((*c == '/' || *c == '\\') && c[1])
            base = c + 1;
    return base;
}

void road_edit(const char *path, int added, int removed, bool ok)
{
    road_point_t *p = road_last();
    if (!p)
        return;
    road_text_end();
    add_mark(p, ok);
    if (!ok)
        return;
    const char *name = base_name(path);
    /* 同じファイルを続けて変えたら 1 つに数える */
    if (p->files == 0 || strcmp(p->file, name) != 0)
        p->files++;
    copy_cut(p->file, sizeof p->file, name, strlen(name));
    p->added += added;
    p->removed += removed;
}

void road_command(const char *command, bool ok)
{
    road_point_t *p = road_last();
    if (!p)
        return;
    road_text_end();
    add_mark(p, ok);
    p->commands++;
    copy_cut(p->command, sizeof p->command, command, strcspn(command, "\r\n"));
    p->command_ok = ok;
}

void road_end(road_state_t state)
{
    road_point_t *p = road_last();
    if (!p)
        return;
    road_text_end();
    p->state = state;
}

/* ---- 見出し ---- */

static bool starts(const char *text, const char *head)
{
    return strncmp(text, head, strlen(head)) == 0;
}

/* 行の頭の Markdown の記号（見出し、箇条書き、引用、番号）を飛ばす */
static const char *skip_marks(const char *s)
{
    for (;;) {
        while (*s == ' ' || *s == '\t')
            s++;
        const char *p = s;
        while (*p == '#' || *p == '>')
            p++;
        if (p == s && (*p == '-' || *p == '*' || *p == '+') && p[1] == ' ')
            p++;
        if (p == s) {
            while (*p >= '0' && *p <= '9')
                p++;
            if (p == s || (*p != '.' && *p != ')') || p[1] != ' ')
                return s;
            p++;
        }
        s = p;
    }
}

/* 文の終わりなら、その記号の長さ */
static size_t sentence_end(const char *s)
{
    static const char *const ends[] = { "。", "！", "？" };
    for (size_t i = 0; i < sizeof ends / sizeof ends[0]; i++)
        if (starts(s, ends[i]))
            return strlen(ends[i]);
    /* 英文のピリオドは、次が空白か行の終わりのときだけ（tune_view.c の点では切らない） */
    if ((*s == '.' || *s == '!' || *s == '?') && (s[1] == ' ' || s[1] == '\n' || s[1] == '\r' || s[1] == '\0'))
        return 1;
    return 0;
}

/* 中身のない前置きだけの文か（記号は除いてある） */
static bool is_preamble(const char *s)
{
    static const char *const words[] = {
        "はい", "了解です", "了解しました", "わかりました", "分かりました", "承知しました", "もちろんです",
        "OK", "Okay", "Sure", "Done", "Got it", "Yes",
    };
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (strcmp(s, words[i]) == 0)
            return true;
    return false;
}

void road_first_sentence(const char *text, char *out, size_t size)
{
    char line[600];
    bool code = false;
    out[0] = '\0';
    while (*text) {
        size_t len = strcspn(text, "\n");
        const char *next = text + len + (text[len] == '\n');
        const char *s = skip_marks(text);
        if (starts(s, "```")) {
            code = !code;
            text = next;
            continue;
        }
        const char *end = text + len;
        while (!code && s < end) {
            size_t n = 0, stop = 0;
            while (s + n < end && (stop = sentence_end(s + n)) == 0)
                n++;
            /* 太字とコードの記号を落とす */
            size_t w = 0;
            for (size_t i = 0; i < n && w + 1 < sizeof line; i++) {
                if (s[i] == '`' || s[i] == '\r' || (s[i] == '*' && (s[i + 1] == '*' || (i > 0 && s[i - 1] == '*'))))
                    continue;
                line[w++] = s[i];
            }
            line[w] = '\0';
            while (w > 0 && line[w - 1] == ' ')
                line[--w] = '\0';
            if (w > 0 && !is_preamble(line)) {
                copy_cut(out, size, line, w);
                return;
            }
            s += n + stop;
            while (s < end && *s == ' ')
                s++;
        }
        text = next;
    }
}

void road_heading(const road_point_t *p, char *out, size_t size)
{
    char buf[ROAD_NAME_MAX + 80];
    out[0] = '\0';
    if (p->state == ROAD_WORKING) {
        snprintf(buf, sizeof buf, "作業中");
    } else if (p->state == ROAD_STOPPED) {
        snprintf(buf, sizeof buf, "中断");
    } else if (p->state == ROAD_FAILED) {
        snprintf(buf, sizeof buf, "失敗");
    } else if (p->files > 1) {
        snprintf(buf, sizeof buf, "%d ファイル  +%d -%d", p->files, p->added, p->removed);
    } else if (p->files == 1) {
        snprintf(buf, sizeof buf, "%s  +%d -%d", p->file, p->added, p->removed);
    } else if (p->commands > 0) {
        snprintf(buf, sizeof buf, "%s  %s", p->command, p->command_ok ? "OK" : "NG");
    } else {
        road_first_sentence(p->answer ? p->answer + p->last_block : "", out, size);
        return;
    }
    copy_cut(out, size, buf, strlen(buf));
}
