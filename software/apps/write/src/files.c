#include "files.h"

#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static bool is_document(const char *name)
{
    size_t n = strlen(name);
    return (n > 3 && strcmp(name + n - 3, ".md") == 0) || (n > 4 && strcmp(name + n - 4, ".txt") == 0);
}

static int compare_entries(const void *pa, const void *pb)
{
    const file_entry_t *a = pa;
    const file_entry_t *b = pb;
    if (a->mtime != b->mtime)
        return a->mtime > b->mtime ? -1 : 1;
    return strcmp(a->name, b->name);
}

#if defined(_WIN32)

#define WPATH 1024

static bool widen(const char *s, wchar_t *out, int max)
{
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, max) > 0;
}

const char *file_sep(void)
{
    return "\\";
}

FILE *file_open(const char *path, const char *mode)
{
    wchar_t wpath[WPATH], wmode[8];
    if (!widen(path, wpath, WPATH) || !widen(mode, wmode, 8))
        return NULL;
    return _wfopen(wpath, wmode);
}

bool file_exists(const char *path)
{
    wchar_t wpath[WPATH];
    return widen(path, wpath, WPATH) && GetFileAttributesW(wpath) != INVALID_FILE_ATTRIBUTES;
}

static bool replace_file(const char *from, const char *to)
{
    wchar_t wfrom[WPATH], wto[WPATH];
    if (!widen(from, wfrom, WPATH) || !widen(to, wto, WPATH))
        return false;
    return MoveFileExW(wfrom, wto, MOVEFILE_REPLACE_EXISTING) != 0;
}

static bool make_dir(const char *dir)
{
    wchar_t wdir[WPATH];
    if (!widen(dir, wdir, WPATH))
        return false;
    return CreateDirectoryW(wdir, NULL) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

int file_list_documents(const char *dir, file_entry_t *out, int max)
{
    char pattern[WPATH];
    wchar_t wpattern[WPATH];
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    if (!widen(pattern, wpattern, WPATH))
        return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wpattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    int n = 0;
    do {
        char name[FILE_NAME_MAX];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof name, NULL, NULL) <= 0)
            continue;
        if (!is_document(name) || n >= max)
            continue;
        memcpy(out[n].name, name, sizeof name);
        out[n].mtime = ((long long)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        out[n].size = ((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    qsort(out, (size_t)n, sizeof out[0], compare_entries);
    return n;
}

const char *file_home(void)
{
    static char home[WPATH];
    if (!home[0]) {
        wchar_t whome[WPATH];
        DWORD n = GetEnvironmentVariableW(L"USERPROFILE", whome, WPATH);
        if (n == 0 || n >= WPATH ||
            WideCharToMultiByte(CP_UTF8, 0, whome, -1, home, sizeof home, NULL, NULL) <= 0)
            snprintf(home, sizeof home, ".");
    }
    return home;
}

#else

const char *file_sep(void)
{
    return "/";
}

FILE *file_open(const char *path, const char *mode)
{
    return fopen(path, mode);
}

bool file_exists(const char *path)
{
    return access(path, F_OK) == 0;
}

static bool replace_file(const char *from, const char *to)
{
    return rename(from, to) == 0;
}

static bool make_dir(const char *dir)
{
    struct stat st;
    if (mkdir(dir, 0755) == 0)
        return true;
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

int file_list_documents(const char *dir, file_entry_t *out, int max)
{
    DIR *d = opendir(dir);
    if (!d)
        return -1;
    int n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(d)) != NULL) {
        if (!is_document(e->d_name) || strlen(e->d_name) >= FILE_NAME_MAX)
            continue;
        char path[1024];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
        out[n].mtime = (long long)st.st_mtime;
        out[n].size = (long long)st.st_size;
        n++;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof out[0], compare_entries);
    return n;
}

const char *file_home(void)
{
    const char *home = getenv("HOME");
    if (!home || !home[0]) {
        const struct passwd *pw = getpwuid(getuid());
        home = pw ? pw->pw_dir : NULL;
    }
    return home && home[0] ? home : ".";
}

#endif

bool file_read_all(const char *path, char **data, size_t *len, size_t max)
{
    FILE *f = file_open(path, "rb");
    if (!f)
        return false;
    bool ok = false;
    char *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        if (size >= 0 && (size_t)size <= max && fseek(f, 0, SEEK_SET) == 0) {
            buf = malloc((size_t)size + 1);
            if (buf && fread(buf, 1, (size_t)size, f) == (size_t)size) {
                buf[size] = '\0';
                *data = buf;
                *len = (size_t)size;
                ok = true;
            }
        }
    }
    if (!ok)
        free(buf);
    fclose(f);
    return ok;
}

bool file_write_all(const char *path, const char *data, size_t len)
{
    char tmp[1100];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
        return false;
    FILE *f = file_open(tmp, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, len, f) == len;
    ok = fflush(f) == 0 && ok;
#if !defined(_WIN32)
    ok = fsync(fileno(f)) == 0 && ok;
#endif
    ok = fclose(f) == 0 && ok;
    if (ok)
        ok = replace_file(tmp, path);
    if (!ok)
        remove(tmp);
    return ok;
}

bool file_make_dirs(const char *dir)
{
    char path[1024];
    size_t n = strlen(dir);
    if (n == 0 || n >= sizeof path)
        return false;
    memcpy(path, dir, n + 1);
    for (size_t i = 1; i < n; i++) {
        if (path[i] == '/' || path[i] == '\\') {
            char c = path[i];
            path[i] = '\0';
            /* ドライブ（C:）やルートは作らない */
            if (path[i - 1] != ':')
                make_dir(path);
            path[i] = c;
        }
    }
    return make_dir(path);
}
