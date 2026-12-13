#include "hosts.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define SEP "\\"
#else
#define SEP "/"
#endif

#define RECENT_MAX 20

static char recent[RECENT_MAX][HOSTS_LEN];
static int recent_n;
static char other[HOSTS_MAX][HOSTS_LEN];
static int other_n;
static char recent_file[600];

bool hosts_valid(const char *dest)
{
    if (!dest || !*dest || *dest == '-' || strlen(dest) >= HOSTS_LEN)
        return false;
    for (const unsigned char *p = (const unsigned char *)dest; *p; p++)
        if (*p <= ' ' || *p == 0x7F || *p == '"' || *p == '\'')
            return false;
    return true;
}

static bool in_recent(const char *dest)
{
    for (int i = 0; i < recent_n; i++)
        if (strcmp(recent[i], dest) == 0)
            return true;
    return false;
}

static bool in_other(const char *dest)
{
    for (int i = 0; i < other_n; i++)
        if (strcmp(other[i], dest) == 0)
            return true;
    return false;
}

static void add_other(const char *dest)
{
    if (hosts_valid(dest) && !in_other(dest) && other_n < HOSTS_MAX)
        snprintf(other[other_n++], HOSTS_LEN, "%s", dest);
}

void hosts_add(const char *dest)
{
    add_other(dest);
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

static void read_ssh_config(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        /* 「Host 名前 名前…」か「Host=名前」。大文字と小文字は区別しない */
        if (tolower((unsigned char)p[0]) != 'h' || tolower((unsigned char)p[1]) != 'o'
            || tolower((unsigned char)p[2]) != 's' || tolower((unsigned char)p[3]) != 't'
            || !(p[4] == ' ' || p[4] == '\t' || p[4] == '='))
            continue;
        p += 4;
        for (char *name = strtok(p, " \t=\r\n"); name; name = strtok(NULL, " \t=\r\n")) {
            if (strpbrk(name, "*?!"))
                continue;
            add_other(name);
        }
    }
    fclose(f);
}

static void save_recent(void)
{
    if (!recent_file[0])
        return;
    FILE *f = fopen(recent_file, "w");
    if (!f) {
        fprintf(stderr, "term: cannot write %s\n", recent_file);
        return;
    }
    for (int i = 0; i < recent_n; i++)
        fprintf(f, "%s\n", recent[i]);
    fclose(f);
}

void hosts_load(const char *recent_path, const char *ssh_config)
{
    recent_n = other_n = 0;
    snprintf(recent_file, sizeof recent_file, "%s", recent_path ? recent_path : "");
    FILE *f = recent_file[0] ? fopen(recent_file, "r") : NULL;
    if (f) {
        char line[HOSTS_LEN + 8];
        while (recent_n < RECENT_MAX && fgets(line, sizeof line, f)) {
            trim(line);
            if (hosts_valid(line) && !in_recent(line))
                snprintf(recent[recent_n++], HOSTS_LEN, "%s", line);
        }
        fclose(f);
    }
    if (ssh_config) {
        read_ssh_config(ssh_config);
    } else {
#if defined(_WIN32)
        const char *home = getenv("USERPROFILE");
#else
        const char *home = getenv("HOME");
#endif
        if (home && *home) {
            char path[600];
            snprintf(path, sizeof path, "%s" SEP ".ssh" SEP "config", home);
            read_ssh_config(path);
        }
    }
}

/* 一覧の i 番目：前に繋いだ所、それに無いほかの所の順 */
static int other_index(int i)
{
    i -= recent_n;
    for (int k = 0; k < other_n; k++) {
        if (in_recent(other[k]))
            continue;
        if (i-- == 0)
            return k;
    }
    return -1;
}

int hosts_count(void)
{
    int n = recent_n;
    for (int k = 0; k < other_n; k++)
        if (!in_recent(other[k]))
            n++;
    return n;
}

const char *hosts_get(int i)
{
    if (i < 0)
        return NULL;
    if (i < recent_n)
        return recent[i];
    int k = other_index(i);
    return k >= 0 ? other[k] : NULL;
}

bool hosts_is_recent(int i)
{
    return i >= 0 && i < recent_n;
}

void hosts_used(const char *dest)
{
    if (!hosts_valid(dest))
        return;
    char keep[HOSTS_LEN];
    snprintf(keep, sizeof keep, "%s", dest);
    int at = recent_n < RECENT_MAX ? recent_n : RECENT_MAX - 1;
    for (int i = 0; i < recent_n; i++)
        if (strcmp(recent[i], keep) == 0) {
            at = i;
            break;
        }
    if (at == recent_n)
        recent_n++;
    memmove(recent[1], recent[0], (size_t)at * HOSTS_LEN);
    snprintf(recent[0], HOSTS_LEN, "%s", keep);
    save_recent();
}

void hosts_forget(const char *dest)
{
    for (int i = 0; i < recent_n; i++) {
        if (strcmp(recent[i], dest) != 0)
            continue;
        memmove(recent[i], recent[i + 1], (size_t)(recent_n - i - 1) * HOSTS_LEN);
        recent_n--;
        save_recent();
        return;
    }
}
