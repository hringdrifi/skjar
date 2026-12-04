#include "json.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 入れ子の深さの上限（壊れた入力で、再帰が深くなりすぎないように） */
#define MAX_DEPTH 32

static const char *skip_ws(const char *p)
{
    while (p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
        p++;
    return p;
}

/* 文字列（p は開きの引用符）の次。壊れていれば NULL */
static const char *string_end(const char *p)
{
    if (*p != '"')
        return NULL;
    for (p++; *p; p++) {
        if (*p == '"')
            return p + 1;
        if (*p == '\\') {
            p++;
            if (!*p)
                return NULL;
        }
    }
    return NULL;
}

static const char *value_end(const char *p, int depth)
{
    p = skip_ws(p);
    if (!p || !*p || depth > MAX_DEPTH)
        return NULL;
    if (*p == '"')
        return string_end(p);
    if (*p == '{' || *p == '[') {
        const char close = (*p == '{') ? '}' : ']';
        const bool object = (*p == '{');
        p = skip_ws(p + 1);
        if (*p == close)
            return p + 1;
        for (;;) {
            if (object) {
                p = string_end(skip_ws(p));
                if (!p)
                    return NULL;
                p = skip_ws(p);
                if (*p != ':')
                    return NULL;
                p++;
            }
            p = value_end(p, depth + 1);
            if (!p)
                return NULL;
            p = skip_ws(p);
            if (*p == close)
                return p + 1;
            if (*p != ',')
                return NULL;
            p++;
        }
    }
    /* 数、true、false、null */
    const char *start = p;
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
        p++;
    return p > start ? p : NULL;
}

const char *json_end(const char *value)
{
    return value ? value_end(value, 0) : NULL;
}

/* キー（p は開きの引用符）が key と同じか。キーにエスケープは使わない前提（プロトコルのキーは英数字だけ） */
static bool key_is(const char *p, const char *end, const char *key)
{
    size_t len = strlen(key);
    return (size_t)(end - p) == len + 2 && memcmp(p + 1, key, len) == 0;
}

const char *json_member(const char *object, const char *key)
{
    const char *p = skip_ws(object);
    if (!p || *p != '{')
        return NULL;
    p = skip_ws(p + 1);
    while (*p && *p != '}') {
        const char *key_start = p;
        const char *key_end = string_end(p);
        if (!key_end)
            return NULL;
        p = skip_ws(key_end);
        if (*p != ':')
            return NULL;
        const char *value = skip_ws(p + 1);
        if (key_is(key_start, key_end, key))
            return value;
        p = value_end(value, 1);
        if (!p)
            return NULL;
        p = skip_ws(p);
        if (*p == ',')
            p = skip_ws(p + 1);
    }
    return NULL;
}

static int hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return -1;
        v = v * 16 + d;
    }
    return v;
}

/* 符号位置を UTF-8 にする。書いたバイト数 */
static int utf8_put(uint32_t cp, char *out)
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

/* UTF-8 の先頭のバイトから、その文字のバイト数 */
static int utf8_len(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;   /* 壊れたバイトは 1 つずつ通す */
}

bool json_string(const char *value, char *out, size_t size)
{
    if (size == 0)
        return false;
    out[0] = '\0';
    const char *p = skip_ws(value);
    if (!p || *p != '"')
        return false;
    size_t n = 0;
    for (p++; *p && *p != '"';) {
        char piece[4];
        int len;
        if (*p == '\\') {
            p++;
            switch (*p) {
            case 'n': piece[0] = '\n'; len = 1; p++; break;
            case 't': piece[0] = '\t'; len = 1; p++; break;
            case 'r': piece[0] = '\r'; len = 1; p++; break;
            case 'b': piece[0] = '\b'; len = 1; p++; break;
            case 'f': piece[0] = '\f'; len = 1; p++; break;
            case 'u': {
                int hi = hex4(p + 1);
                if (hi < 0)
                    return false;
                p += 5;
                uint32_t cp = (uint32_t)hi;
                /* サロゲートペア（U+10000 以上の字）は、2 つで 1 文字 */
                if (hi >= 0xD800 && hi <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                    int lo = hex4(p + 2);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000u + (((uint32_t)hi - 0xD800u) << 10) + ((uint32_t)lo - 0xDC00u);
                        p += 6;
                    }
                }
                if (cp >= 0xD800 && cp <= 0xDFFF)
                    cp = 0xFFFD;    /* 片方だけのサロゲート */
                len = utf8_put(cp, piece);
                break;
            }
            case '\0':
                return false;
            default:    /* \" \\ \/ */
                piece[0] = *p;
                len = 1;
                p++;
                break;
            }
        } else {
            len = utf8_len((unsigned char)*p);
            for (int i = 0; i < len; i++) {
                if (!p[i]) {
                    len = i;
                    break;
                }
                piece[i] = p[i];
            }
            p += len;
        }
        if (n + (size_t)len >= size)
            break;      /* 入り切らない：文字の切れ目で切る */
        memcpy(out + n, piece, (size_t)len);
        n += (size_t)len;
    }
    out[n] = '\0';
    return true;
}

bool json_get_string(const char *object, const char *key, char *out, size_t size)
{
    if (size)
        out[0] = '\0';
    const char *value = json_member(object, key);
    return value && json_string(value, out, size);
}

bool json_get_bool(const char *object, const char *key, bool fallback)
{
    const char *value = json_member(object, key);
    if (!value)
        return fallback;
    if (strncmp(value, "true", 4) == 0)
        return true;
    if (strncmp(value, "false", 5) == 0)
        return false;
    return fallback;
}

double json_get_number(const char *object, const char *key, double fallback)
{
    const char *value = json_member(object, key);
    if (!value || !(*value == '-' || (*value >= '0' && *value <= '9')))
        return fallback;
    return strtod(value, NULL);
}

bool json_member_is(const char *object, const char *key, const char *text)
{
    char buf[64];
    return json_get_string(object, key, buf, sizeof buf) && strcmp(buf, text) == 0;
}

const char *json_array_first(const char *array)
{
    const char *p = skip_ws(array);
    if (!p || *p != '[')
        return NULL;
    p = skip_ws(p + 1);
    return (*p && *p != ']') ? p : NULL;
}

const char *json_array_next(const char *element)
{
    const char *p = skip_ws(json_end(element));
    if (!p || *p != ',')
        return NULL;
    return skip_ws(p + 1);
}

bool json_quote(const char *text, char *out, size_t size)
{
    size_t n = 0;
    if (size < 3)
        goto fail;
    out[n++] = '"';
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        char esc[8];
        size_t len;
        switch (*p) {
        case '"':  memcpy(esc, "\\\"", 2); len = 2; break;
        case '\\': memcpy(esc, "\\\\", 2); len = 2; break;
        case '\n': memcpy(esc, "\\n", 2); len = 2; break;
        case '\r': memcpy(esc, "\\r", 2); len = 2; break;
        case '\t': memcpy(esc, "\\t", 2); len = 2; break;
        default:
            if (*p < 0x20) {
                len = (size_t)snprintf(esc, sizeof esc, "\\u%04x", *p);
            } else {
                esc[0] = (char)*p;  /* UTF-8 はそのまま */
                len = 1;
            }
            break;
        }
        if (n + len + 2 > size)
            goto fail;
        memcpy(out + n, esc, len);
        n += len;
    }
    out[n++] = '"';
    out[n] = '\0';
    return true;
fail:
    if (size >= 3)
        memcpy(out, "\"\"", 3);
    else if (size)
        out[0] = '\0';
    return false;
}
