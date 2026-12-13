#include "applist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <io.h>
#define SEP "\\"
#define PATH_LIST_SEP ';'
#define EXE_SUFFIX ".exe"
#else
#include <dirent.h>
#include <unistd.h>
#define SEP "/"
#define PATH_LIST_SEP ':'
#define EXE_SUFFIX ""
#endif

#define SUFFIX ".app"

static void copy(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src);
}

bool applist_parse(const char *text, app_entry_t *out)
{
    memset(out, 0, sizeof *out);
    out->order = 100;
    while (*text) {
        char line[320];
        size_t n = strcspn(text, "\n");
        size_t len = n < sizeof line - 1 ? n : sizeof line - 1;
        memcpy(line, text, len);
        line[len] = '\0';
        text += n + (text[n] == '\n');
        /* 行末の空白と CR を落とす */
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t'))
            line[--len] = '\0';
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq)
            continue;
        *eq = '\0';
        const char *key = line, *val = eq + 1;
        if (strcmp(key, "name") == 0)
            copy(out->name, sizeof out->name, val);
        else if (strcmp(key, "about") == 0)
            copy(out->about, sizeof out->about, val);
        else if (strcmp(key, "exec") == 0)
            copy(out->exec, sizeof out->exec, val);
        else if (strcmp(key, "order") == 0)
            out->order = atoi(val);
        else if (strcmp(key, "keys") == 0)
            out->keys_to_pc = strcmp(val, "pc") == 0;
        else if (strcmp(key, "user") == 0)
            out->as_root = strcmp(val, "root") == 0;
    }
    return out->name[0] != '\0' && out->exec[0] != '\0';
}

int applist_split(char *command, char **argv, int max)
{
    int n = 0;
    char *p = command;
    while (n < max - 1) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        argv[n++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
        if (*p)
            *p++ = '\0';
    }
    argv[n] = NULL;
    return n;
}

static bool runnable(const char *path)
{
#if defined(_WIN32)
    return _access(path, 0) == 0;
#else
    return access(path, X_OK) == 0;
#endif
}

static bool has_separator(const char *s)
{
    return strchr(s, '/') != NULL || strchr(s, '\\') != NULL;
}

/* exec の最初の語から、実行ファイルを探す */
bool applist_find(const char *exec, const char *bin_dir, char *out, size_t size)
{
    char name[200];
    copy(name, sizeof name, exec);
    name[strcspn(name, " \t")] = '\0';
    if (has_separator(name)) {
        copy(out, size, name);
        return runnable(out);
    }
    if (bin_dir && *bin_dir) {
        snprintf(out, size, "%s" SEP "%s" EXE_SUFFIX, bin_dir, name);
        if (runnable(out))
            return true;
    }
    const char *path = getenv("PATH");
    while (path && *path) {
        size_t n = strcspn(path, (const char[]){ PATH_LIST_SEP, '\0' });
        if (n > 0 && n < size) {
            snprintf(out, size, "%.*s" SEP "%s" EXE_SUFFIX, (int)n, path, name);
            if (runnable(out))
                return true;
        }
        path += n + (path[n] != '\0');
    }
    out[0] = '\0';
    return false;
}

static int by_order(const void *a, const void *b)
{
    const app_entry_t *x = a, *y = b;
    if (x->order != y->order)
        return x->order < y->order ? -1 : 1;
    return strcmp(x->name, y->name);
}

static bool is_app_file(const char *file)
{
    size_t n = strlen(file);
    return n > sizeof SUFFIX - 1 && strcmp(file + n - (sizeof SUFFIX - 1), SUFFIX) == 0;
}

static app_entry_t *find_name(app_entry_t *list, int count, const char *name)
{
    for (int i = 0; i < count; i++)
        if (strcmp(list[i].name, name) == 0)
            return &list[i];
    return NULL;
}

/* 登録ファイルを 1 つ読んで out に足す。実行ファイルが見つからないものも、installed = false で足す。
 * 同じ名前がもうあれば足さない（先に読んだフォルダが勝つ。ただし、先のものが入っていなくて、こちらが
 * 入っていれば置き換える） */
static void add_file(const char *dir, const char *file, const char *bin_dir, app_entry_t *out, int max, int *count)
{
    if (!is_app_file(file))
        return;
    char path[600];
    snprintf(path, sizeof path, "%s" SEP "%s", dir, file);
    FILE *f = fopen(path, "rb");
    if (!f)
        return;
    char text[2048];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    app_entry_t e;
    if (!applist_parse(text, &e)) {
        fprintf(stderr, "apps: %s needs name= and exec=\n", path);
        return;
    }
    e.installed = applist_find(e.exec, bin_dir, e.path, sizeof e.path);
    snprintf(e.preview, sizeof e.preview, "A:%s.png", path);
    app_entry_t *same = find_name(out, *count, e.name);
    if (same) {
        if (!same->installed && e.installed)
            *same = e;
        return;
    }
    if (*count >= max)
        return;
    if (!e.installed)
        fprintf(stderr, "apps: %s is not installed (%s)\n", e.name, e.exec);
    out[(*count)++] = e;
}

int applist_load(const char *dir, const char *bin_dir, app_entry_t *out, int count, int max)
{
#if defined(_WIN32)
    char pattern[600];
    snprintf(pattern, sizeof pattern, "%s\\*" SUFFIX, dir);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pattern, &fd);
    if (h == -1) {
        /* 登録ファイルが 1 つもないのか、フォルダがないのか */
        return _access(dir, 0) == 0 ? count : -1;
    }
    do {
        add_file(dir, fd.name, bin_dir, out, max, &count);
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
#else
    DIR *d = opendir(dir);
    if (!d)
        return -1;
    for (struct dirent *ent; (ent = readdir(d)) != NULL;)
        add_file(dir, ent->d_name, bin_dir, out, max, &count);
    closedir(d);
#endif
    qsort(out, (size_t)count, sizeof *out, by_order);
    return count;
}
