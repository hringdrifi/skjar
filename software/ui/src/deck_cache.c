#include "deck_cache.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <utime.h>

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir((p), 0755)
#endif

#include "sha256.h"

#define TOUCH_S (24 * 60 * 60)

typedef struct {
    uint8_t id[DECK_ID_LEN];
    size_t len;
    time_t used;
} file_t;

static char dir[400];                   /* 空なら SD カードには置かない */
static size_t disk_limit, disk_bytes, ram_limit, ram_bytes;
static file_t *files;
static size_t file_count, file_cap;
static deck_blob_t *blobs;
static uint32_t use_counter;

static void path_of(char *out, size_t size, const uint8_t id[DECK_ID_LEN], const char *suffix)
{
    char hex[DECK_ID_LEN * 2 + 1];
    for (int i = 0; i < DECK_ID_LEN; i++)
        snprintf(hex + i * 2, 3, "%02x", id[i]);
    snprintf(out, size, "%s/%s%s", dir, hex, suffix);
}

static bool id_from_name(const char *name, uint8_t id[DECK_ID_LEN])
{
    if (strlen(name) != DECK_ID_LEN * 2 + 4 || strcmp(name + DECK_ID_LEN * 2, ".png") != 0
        || strspn(name, "0123456789abcdef") < DECK_ID_LEN * 2)
        return false;
    for (int i = 0; i < DECK_ID_LEN; i++) {
        unsigned v;
        sscanf(name + i * 2, "%2x", &v);
        id[i] = (uint8_t)v;
    }
    return true;
}

static void make_dirs(const char *path)
{
    char part[sizeof dir];
    snprintf(part, sizeof part, "%s", path);
    for (char *p = part + 1; *p; p++) {
        if (*p != '/' && *p != '\\')
            continue;
        char c = *p;
        *p = '\0';
        MKDIR(part);
        *p = c;
    }
    MKDIR(part);
}

static file_t *find_file(const uint8_t id[DECK_ID_LEN])
{
    for (size_t i = 0; i < file_count; i++)
        if (memcmp(files[i].id, id, DECK_ID_LEN) == 0)
            return &files[i];
    return NULL;
}

static bool add_file(const uint8_t id[DECK_ID_LEN], size_t len, time_t used)
{
    if (file_count == file_cap) {
        size_t cap = file_cap ? file_cap * 2 : 256;
        file_t *grown = realloc(files, cap * sizeof *files);
        if (!grown)
            return false;
        files = grown;
        file_cap = cap;
    }
    file_t *f = &files[file_count++];
    memcpy(f->id, id, DECK_ID_LEN);
    f->len = len;
    f->used = used;
    disk_bytes += len;
    return true;
}

static void drop_file(file_t *f)
{
    char path[512];
    path_of(path, sizeof path, f->id, ".png");
    remove(path);
    disk_bytes -= f->len;
    *f = files[--file_count];
}

static void trim_disk(void)
{
    if (disk_bytes <= disk_limit)
        return;
    /* 上限を少し下回るまで消す（1 枚入れるたびに消すのを避ける） */
    while (file_count && disk_bytes > disk_limit / 10 * 9) {
        file_t *oldest = files;
        for (size_t i = 1; i < file_count; i++)
            if (files[i].used < oldest->used)
                oldest = &files[i];
        drop_file(oldest);
    }
}

void deck_cache_init(const char *path, size_t disk, size_t ram)
{
    disk_limit = disk;
    ram_limit = ram;
    disk_bytes = ram_bytes = 0;
    file_count = 0;
    dir[0] = '\0';
    if (!path || strlen(path) >= sizeof dir || disk == 0)
        return;
    make_dirs(path);
    DIR *d = opendir(path);
    if (!d) {
        fprintf(stderr, "deck: cannot use %s (%s), images are kept in memory only\n", path, strerror(errno));
        return;
    }
    snprintf(dir, sizeof dir, "%s", path);
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        char full[700];
        uint8_t id[DECK_ID_LEN];
        struct stat st;
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        size_t n = strlen(e->d_name);
        if (n == DECK_ID_LEN * 2 + 4 && strcmp(e->d_name + n - 4, ".tmp") == 0)
            remove(full);               /* 書きかけ */
        else if (id_from_name(e->d_name, id) && stat(full, &st) == 0)
            add_file(id, (size_t)st.st_size, st.st_mtime);
    }
    closedir(d);
    trim_disk();
}

static void free_blob(deck_blob_t *b)
{
    for (deck_blob_t **p = &blobs; *p; p = &(*p)->next) {
        if (*p == b) {
            *p = b->next;
            break;
        }
    }
    ram_bytes -= b->len;
    free(b->data);
    free(b);
}

static void trim_ram(void)
{
    while (ram_bytes > ram_limit) {
        deck_blob_t *oldest = NULL;
        for (deck_blob_t *b = blobs; b; b = b->next)
            if (b->refs == 0 && (!oldest || b->used < oldest->used))
                oldest = b;
        if (!oldest)
            return;
        free_blob(oldest);
    }
}

void deck_cache_deinit(void)
{
    while (blobs)
        free_blob(blobs);
    free(files);
    files = NULL;
    file_count = file_cap = 0;
    dir[0] = '\0';
}

static deck_blob_t *find_blob(const uint8_t id[DECK_ID_LEN])
{
    for (deck_blob_t *b = blobs; b; b = b->next)
        if (memcmp(b->id, id, DECK_ID_LEN) == 0)
            return b;
    return NULL;
}

static bool matches(const uint8_t id[DECK_ID_LEN], const uint8_t *data, size_t len)
{
    uint8_t hash[32];
    sha256(data, len, hash);
    return memcmp(hash, id, DECK_ID_LEN) == 0;
}

/* data をもらい受けて、メモリに置く */
static deck_blob_t *add_blob(const uint8_t id[DECK_ID_LEN], uint8_t *data, size_t len)
{
    deck_blob_t *b = calloc(1, sizeof *b);
    if (!b) {
        free(data);
        return NULL;
    }
    memcpy(b->id, id, DECK_ID_LEN);
    b->data = data;
    b->len = len;
    b->used = ++use_counter;
    b->next = blobs;
    blobs = b;
    ram_bytes += len;
    return b;
}

static deck_blob_t *load(const uint8_t id[DECK_ID_LEN])
{
    file_t *f = dir[0] ? find_file(id) : NULL;
    if (!f)
        return NULL;
    char path[512];
    path_of(path, sizeof path, id, ".png");
    uint8_t *data = f->len ? malloc(f->len) : NULL;
    FILE *in = data ? fopen(path, "rb") : NULL;
    bool ok = in && fread(data, 1, f->len, in) == f->len;
    if (in)
        fclose(in);
    if (!ok || !matches(id, data, f->len)) {
        fprintf(stderr, "deck: %s is damaged, fetching it again\n", path);
        free(data);
        drop_file(f);
        return NULL;
    }
    time_t now = time(NULL);
    if (now - f->used > TOUCH_S || now < f->used) {
        f->used = now;
        utime(path, NULL);
    }
    return add_blob(id, data, f->len);
}

deck_blob_t *deck_cache_get(const uint8_t id[DECK_ID_LEN])
{
    deck_blob_t *b = find_blob(id);
    if (!b)
        b = load(id);
    if (!b)
        return NULL;
    b->refs++;
    b->used = ++use_counter;
    trim_ram();
    return b;
}

void deck_cache_release(deck_blob_t *b)
{
    if (!b)
        return;
    b->refs--;
    trim_ram();
}

bool deck_cache_has(const uint8_t id[DECK_ID_LEN])
{
    return find_blob(id) || (dir[0] && find_file(id));
}

static void save(const uint8_t id[DECK_ID_LEN], const uint8_t *data, size_t len)
{
    char tmp[512], path[512];
    path_of(tmp, sizeof tmp, id, ".tmp");
    path_of(path, sizeof path, id, ".png");
    FILE *out = fopen(tmp, "wb");
    bool ok = out && fwrite(data, 1, len, out) == len;
    if (out && fclose(out) != 0)
        ok = false;
    if (ok) {
#if defined(_WIN32)
        remove(path);                   /* Windows の rename は、上書きしない */
#endif
        ok = rename(tmp, path) == 0;
    }
    if (!ok) {
        fprintf(stderr, "deck: cannot write %s (%s)\n", path, strerror(errno));
        remove(tmp);
        return;
    }
    if (add_file(id, len, time(NULL)))
        trim_disk();
}

bool deck_cache_put(const uint8_t id[DECK_ID_LEN], uint8_t *data, size_t len, bool persist)
{
    if (!matches(id, data, len)) {
        free(data);
        return false;
    }
    if (persist && dir[0] && len <= disk_limit / 2 && !find_file(id))
        save(id, data, len);
    if (find_blob(id)) {
        free(data);
        return true;
    }
    if (!add_blob(id, data, len))
        return false;
    trim_ram();
    return true;
}

size_t deck_cache_disk_bytes(void)
{
    return disk_bytes;
}
