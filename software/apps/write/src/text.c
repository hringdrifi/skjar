#include "text.h"

#include <stdlib.h>
#include <string.h>

int utf8_decode(const char *s, size_t len, unsigned *cp)
{
    const unsigned char *u = (const unsigned char *)s;
    if (len == 0) {
        *cp = 0;
        return 0;
    }
    int n = 1;
    unsigned c = u[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if (c >= 0xC2 && c <= 0xDF) { n = 2; c &= 0x1F; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 3; c &= 0x0F; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 4; c &= 0x07; }
    else { *cp = 0xFFFD; return 1; }
    if ((size_t)n > len) {
        *cp = 0xFFFD;
        return 1;
    }
    for (int i = 1; i < n; i++) {
        if ((u[i] & 0xC0) != 0x80) {
            *cp = 0xFFFD;
            return 1;
        }
        c = (c << 6) | (u[i] & 0x3F);
    }
    *cp = c;
    return n;
}

int utf8_encode(unsigned cp, char *out)
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static bool reserve(text_t *t, size_t need)
{
    if (need + 1 <= t->cap)
        return true;
    size_t cap = t->cap ? t->cap : 1024;
    while (cap < need + 1)
        cap *= 2;
    char *p = realloc(t->data, cap);
    if (!p)
        return false;
    t->data = p;
    t->cap = cap;
    return true;
}

static void edit_free(text_edit_t *e)
{
    free(e->del);
    free(e->ins);
    memset(e, 0, sizeof *e);
}

static void clear_undo(text_t *t)
{
    for (int i = 0; i < t->undo_count; i++)
        edit_free(&t->undo[i]);
    t->undo_count = 0;
    t->undo_pos = 0;
    t->merge = false;
}

void text_init(text_t *t)
{
    memset(t, 0, sizeof *t);
    reserve(t, 0);
    if (t->data)
        t->data[0] = '\0';
    t->next_id = 1;
}

void text_free(text_t *t)
{
    clear_undo(t);
    free(t->data);
    memset(t, 0, sizeof *t);
}

bool text_set(text_t *t, const char *data, size_t len)
{
    if (!reserve(t, len))
        return false;
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        if (data[i] == '\r' || data[i] == '\0')
            continue;
        t->data[n++] = data[i];
    }
    t->data[n] = '\0';
    t->len = n;
    clear_undo(t);
    t->state_id = t->next_id++;
    t->saved_id = t->state_id;
    return true;
}

/* 記録を取らずに書き換える */
static bool raw_replace(text_t *t, size_t pos, size_t del_len, const char *ins, size_t ins_len)
{
    if (pos > t->len || del_len > t->len - pos)
        return false;
    if (!reserve(t, t->len - del_len + ins_len))
        return false;
    memmove(t->data + pos + ins_len, t->data + pos + del_len, t->len - pos - del_len);
    if (ins_len)
        memcpy(t->data + pos, ins, ins_len);
    t->len = t->len - del_len + ins_len;
    t->data[t->len] = '\0';
    return true;
}

static char *copy_bytes(const char *s, size_t len)
{
    char *p = malloc(len + 1);
    if (p) {
        if (len)
            memcpy(p, s, len);
        p[len] = '\0';
    }
    return p;
}

bool text_replace(text_t *t, size_t pos, size_t del_len, const char *ins, size_t ins_len,
                  size_t cursor_before, size_t cursor_after)
{
    if (pos > t->len || del_len > t->len - pos)
        return false;
    if (del_len == 0 && ins_len == 0)
        return true;

    /* やり直しの記録は捨てる */
    while (t->undo_count > t->undo_pos)
        edit_free(&t->undo[--t->undo_count]);

    /* 続けて打った文字（改行でないもの）は、前の記録につなげる */
    text_edit_t *last = t->undo_pos > 0 ? &t->undo[t->undo_pos - 1] : NULL;
    bool plain = del_len == 0 && memchr(ins, '\n', ins_len) == NULL;
    if (t->merge && plain && last && last->del_len == 0 && pos == last->pos + last->ins_len &&
        last->id_after == t->state_id && last->id_after != t->saved_id) {
        char *grown = realloc(last->ins, last->ins_len + ins_len + 1);
        if (!grown || !raw_replace(t, pos, 0, ins, ins_len)) {
            if (grown)
                last->ins = grown;
            return false;
        }
        memcpy(grown + last->ins_len, ins, ins_len);
        last->ins = grown;
        last->ins_len += ins_len;
        last->ins[last->ins_len] = '\0';
        last->cursor_after = cursor_after;
        last->id_after = t->state_id = t->next_id++;
        return true;
    }

    text_edit_t e;
    memset(&e, 0, sizeof e);
    e.pos = pos;
    e.del = copy_bytes(t->data + pos, del_len);
    e.del_len = del_len;
    e.ins = copy_bytes(ins, ins_len);
    e.ins_len = ins_len;
    e.cursor_before = cursor_before;
    e.cursor_after = cursor_after;
    e.id_before = t->state_id;
    if (!e.del || !e.ins || !raw_replace(t, pos, del_len, ins, ins_len)) {
        edit_free(&e);
        return false;
    }
    e.id_after = t->state_id = t->next_id++;

    if (t->undo_count == TEXT_UNDO_MAX) {
        edit_free(&t->undo[0]);
        memmove(&t->undo[0], &t->undo[1], sizeof t->undo[0] * (TEXT_UNDO_MAX - 1));
        t->undo_count--;
        t->undo_pos--;
    }
    t->undo[t->undo_count++] = e;
    t->undo_pos = t->undo_count;
    t->merge = plain;
    return true;
}

void text_break_undo(text_t *t)
{
    t->merge = false;
}

bool text_undo(text_t *t, size_t *cursor)
{
    if (t->undo_pos == 0)
        return false;
    text_edit_t *e = &t->undo[t->undo_pos - 1];
    if (!raw_replace(t, e->pos, e->ins_len, e->del, e->del_len))
        return false;
    t->undo_pos--;
    t->state_id = e->id_before;
    t->merge = false;
    *cursor = e->cursor_before;
    return true;
}

bool text_redo(text_t *t, size_t *cursor)
{
    if (t->undo_pos == t->undo_count)
        return false;
    text_edit_t *e = &t->undo[t->undo_pos];
    if (!raw_replace(t, e->pos, e->del_len, e->ins, e->ins_len))
        return false;
    t->undo_pos++;
    t->state_id = e->id_after;
    t->merge = false;
    *cursor = e->cursor_after;
    return true;
}

bool text_modified(const text_t *t)
{
    return t->state_id != t->saved_id;
}

void text_mark_saved(text_t *t)
{
    t->saved_id = t->state_id;
    t->merge = false;
}

size_t text_next(const text_t *t, size_t pos)
{
    if (pos >= t->len)
        return t->len;
    pos++;
    while (pos < t->len && ((unsigned char)t->data[pos] & 0xC0) == 0x80)
        pos++;
    return pos;
}

size_t text_prev(const text_t *t, size_t pos)
{
    if (pos == 0)
        return 0;
    if (pos > t->len)
        pos = t->len;
    pos--;
    while (pos > 0 && ((unsigned char)t->data[pos] & 0xC0) == 0x80)
        pos--;
    return pos;
}

size_t text_line_start(const text_t *t, size_t pos)
{
    if (pos > t->len)
        pos = t->len;
    while (pos > 0 && t->data[pos - 1] != '\n')
        pos--;
    return pos;
}

size_t text_line_end(const text_t *t, size_t pos)
{
    if (pos > t->len)
        pos = t->len;
    const char *nl = memchr(t->data + pos, '\n', t->len - pos);
    return nl ? (size_t)(nl - t->data) : t->len;
}

size_t text_count_chars(const text_t *t)
{
    size_t n = 0;
    for (size_t i = 0; i < t->len; i++) {
        unsigned char c = (unsigned char)t->data[i];
        if (c != '\n' && (c & 0xC0) != 0x80)
            n++;
    }
    return n;
}
