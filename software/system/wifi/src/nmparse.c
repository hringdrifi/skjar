#include "nmparse.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int nmparse_fields(const char *line, char *buf, size_t size, char **out, int max)
{
    if (size == 0 || max <= 0)
        return 0;
    int n = 0;
    size_t w = 0;
    out[n++] = buf;
    for (const char *p = line; *p && *p != '\n' && *p != '\r'; p++) {
        if (w + 1 >= size)
            break;
        if (*p == '\\' && (p[1] == ':' || p[1] == '\\')) {
            buf[w++] = *++p;
        } else if (*p == ':') {
            buf[w++] = '\0';
            if (n >= max)
                break;
            out[n++] = buf + w;
        } else {
            buf[w++] = *p;
        }
    }
    buf[w] = '\0';
    return n;
}

void nmparse_unescape(const char *in, char *out, size_t size)
{
    size_t w = 0;
    if (size == 0)
        return;
    for (const char *p = in; *p && *p != '\n' && *p != '\r' && w + 1 < size; p++) {
        if (*p == '\\' && (p[1] == ':' || p[1] == '\\'))
            p++;
        out[w++] = *p;
    }
    out[w] = '\0';
}

/* text の次の行を line に取り出す。行がなければ NULL */
static const char *next_line(const char *text, char *line, size_t size)
{
    if (!text || !*text)
        return NULL;
    size_t n = strcspn(text, "\n");
    size_t len = n < size - 1 ? n : size - 1;
    memcpy(line, text, len);
    line[len] = '\0';
    return text + n + (text[n] == '\n');
}

static void copy(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src);
}

static int compare_nets(const void *a, const void *b)
{
    const net_t *x = a, *y = b;
    if (x->in_use != y->in_use)
        return x->in_use ? -1 : 1;
    if (x->signal != y->signal)
        return y->signal - x->signal;
    return strcmp(x->ssid, y->ssid);
}

int nmparse_wifi_list(const char *text, net_t *out, int max)
{
    int n = 0;
    char line[512], buf[512];
    while ((text = next_line(text, line, sizeof line)) != NULL) {
        char *f[4];
        if (nmparse_fields(line, buf, sizeof buf, f, 4) < 4 || !f[1][0])
            continue;
        bool in_use = strcmp(f[0], "*") == 0;
        int signal = atoi(f[2]);
        signal = signal < 0 ? 0 : signal > 100 ? 100 : signal;
        const char *sec = strcmp(f[3], "--") == 0 ? "" : f[3];
        int i;
        for (i = 0; i < n; i++)
            if (strcmp(out[i].ssid, f[1]) == 0)
                break;
        if (i < n) {
            if (signal > out[i].signal)
                out[i].signal = signal;
            out[i].in_use |= in_use;
            continue;
        }
        if (n >= max)
            continue;
        memset(&out[n], 0, sizeof out[n]);
        copy(out[n].ssid, sizeof out[n].ssid, f[1]);
        copy(out[n].security, sizeof out[n].security, sec);
        out[n].signal = signal;
        out[n].in_use = in_use;
        n++;
    }
    qsort(out, (size_t)n, sizeof out[0], compare_nets);
    return n;
}

bool nmparse_wifi_device(const char *text, char *dev, size_t dev_size, char *connection, size_t conn_size)
{
    char line[512], buf[512];
    while ((text = next_line(text, line, sizeof line)) != NULL) {
        char *f[4];
        if (nmparse_fields(line, buf, sizeof buf, f, 4) < 4 || strcmp(f[1], "wifi") != 0)
            continue;
        copy(dev, dev_size, f[0]);
        /* つながっていないとき、CONNECTION は "--"（-t でも出る版がある）か空 */
        copy(connection, conn_size, strcmp(f[3], "--") == 0 ? "" : f[3]);
        return true;
    }
    return false;
}

int nmparse_wifi_profiles(const char *text, char names[][NET_NAME_MAX], int max)
{
    int n = 0;
    char line[512], buf[512];
    while (n < max && (text = next_line(text, line, sizeof line)) != NULL) {
        char *f[2];
        if (nmparse_fields(line, buf, sizeof buf, f, 2) < 2 || !f[0][0])
            continue;
        if (strcmp(f[1], "802-11-wireless") != 0 && strcmp(f[1], "wifi") != 0)
            continue;
        copy(names[n++], NET_NAME_MAX, f[0]);
    }
    return n;
}

bool nmparse_ip4(const char *text, char *ip, size_t size)
{
    char line[512];
    while ((text = next_line(text, line, sizeof line)) != NULL) {
        if (strncmp(line, "IP4.ADDRESS", 11) != 0)
            continue;
        const char *v = strchr(line, ':');
        if (!v || !v[1])
            continue;
        copy(ip, size, v + 1);
        ip[strcspn(ip, "/\r")] = '\0';
        return ip[0] != '\0';
    }
    return false;
}

void nmparse_mark_saved(net_t *nets, int n, const char *ssid, const char *profile)
{
    for (int i = 0; i < n; i++)
        if (strcmp(nets[i].ssid, ssid) == 0 && !nets[i].profile[0])
            copy(nets[i].profile, sizeof nets[i].profile, profile);
}

int nmparse_bars(int signal)
{
    return signal >= 75 ? 4 : signal >= 50 ? 3 : signal >= 30 ? 2 : signal > 5 ? 1 : 0;
}

bool nmparse_psk_ok(const char *pw)
{
    size_t len = strlen(pw);
    if (len == 64) {
        for (size_t i = 0; i < len; i++)
            if (!isxdigit((unsigned char)pw[i]))
                return false;
        return true;
    }
    if (len < 8 || len > 63)
        return false;
    for (size_t i = 0; i < len; i++)
        if ((unsigned char)pw[i] < 0x20 || (unsigned char)pw[i] > 0x7E)
            return false;
    return true;
}

void nmparse_error(const char *text, char *out, size_t size)
{
    char line[512], last[512] = "";
    while ((text = next_line(text, line, sizeof line)) != NULL) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '.'))
            line[--len] = '\0';
        if (len > 0)
            copy(last, sizeof last, line);
    }
    const char *p = last;
    if (strncmp(p, "Error: ", 7) == 0)
        p += 7;
    copy(out, size, p[0] ? p : "nmcli failed");
}
