/* applist.c（Apps タブの登録ファイル）のテスト */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#define EXE ".exe"
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir((p), 0755)
#define EXE ""
#endif

#include "../src/applist.h"

static int failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        failures++;
        return;
    }
    fputs(text, f);
    fclose(f);
#if !defined(_WIN32)
    chmod(path, 0755);
#endif
}

static void test_parse(void)
{
    app_entry_t e;
    CHECK(applist_parse("# comment\r\nname=Typing\r\nabout=Timed test  \nexec=skjar-type --zoom 50\norder=10\n", &e));
    CHECK(strcmp(e.name, "Typing") == 0);
    CHECK(strcmp(e.about, "Timed test") == 0);      /* 行末の空白と CR は落とす */
    CHECK(strcmp(e.exec, "skjar-type --zoom 50") == 0);
    CHECK(e.order == 10);
    CHECK(!e.keys_to_pc && !e.as_root);

    CHECK(applist_parse("name=Neko\nexec=skjar-neko\nkeys=pc\nuser=root", &e));    /* 最後の行に改行がない */
    CHECK(e.order == 100);
    CHECK(e.keys_to_pc && e.as_root);

    CHECK(!applist_parse("name=No command\n", &e));
    CHECK(!applist_parse("exec=skjar-type\n", &e));
    CHECK(!applist_parse("", &e));
}

static void test_split(void)
{
    char cmd[] = "  skjar-doom  --triple\t/home/pi/doom1.wad ";
    char *argv[APPLIST_MAX_ARGS];
    CHECK(applist_split(cmd, argv, APPLIST_MAX_ARGS) == 3);
    CHECK(strcmp(argv[0], "skjar-doom") == 0);
    CHECK(strcmp(argv[1], "--triple") == 0);
    CHECK(strcmp(argv[2], "/home/pi/doom1.wad") == 0);
    CHECK(argv[3] == NULL);

    char many[] = "a b c d";
    char *few[3];
    CHECK(applist_split(many, few, 3) == 2);    /* 入りきらない分は捨てる（最後は NULL） */
    CHECK(few[2] == NULL);
}

/* 一時フォルダの下のパス（呼ぶたびに別の入れ物を返す） */
static const char *tmp(const char *rel)
{
    static char buf[8][600];
    static int next;
#if defined(_WIN32)
    const char *base = getenv("TEMP");
#else
    const char *base = getenv("TMPDIR");
    if (!base || !*base)
        base = "/tmp";
#endif
    char *out = buf[next++ % 8];
    snprintf(out, sizeof buf[0], "%s/skjar-applist-test%s", base && *base ? base : ".", rel);
    return out;
}

static void test_load(void)
{
    /* 一時フォルダに、登録ファイルとにせものの実行ファイルを置く */
    MKDIR(tmp(""));
    MKDIR(tmp("/apps"));
    MKDIR(tmp("/bin"));
    write_file(tmp("/bin/skjar-b" EXE), "");
    write_file(tmp("/bin/skjar-a" EXE), "");
    write_file(tmp("/apps/b.app"), "name=Bravo\nexec=skjar-b\norder=20\n");
    write_file(tmp("/apps/a.app"), "name=Alpha\nexec=skjar-a --flag\norder=30\n");
    write_file(tmp("/apps/c.app"), "name=Charlie\nexec=skjar-a\norder=20\n");
    write_file(tmp("/apps/missing.app"), "name=Missing\nexec=skjar-not-installed-anywhere\n");
    write_file(tmp("/apps/broken.app"), "name=Broken\n");
    write_file(tmp("/apps/notes.txt"), "name=Notes\nexec=skjar-a\n");

    app_entry_t list[APPLIST_MAX];
    int n = applist_load(tmp("/apps"), tmp("/bin"), list, 0, APPLIST_MAX);
    CHECK(n == 4);      /* 項目が足りない・.app でないものは出さない。実行ファイルがないものは出す */
    if (n == 4) {
        CHECK(strcmp(list[0].name, "Bravo") == 0);      /* order の順、同じなら名前の順 */
        CHECK(strcmp(list[1].name, "Charlie") == 0);
        CHECK(strcmp(list[2].name, "Alpha") == 0);
        CHECK(strcmp(list[3].name, "Missing") == 0);
        CHECK(list[0].installed && list[1].installed && list[2].installed);
        CHECK(!list[3].installed);
        CHECK(strstr(list[2].path, "skjar-a") != NULL);
        CHECK(strstr(list[2].path, "--flag") == NULL);  /* 実行ファイルのパスに引数は入らない */
        CHECK(strstr(list[2].preview, "a.app.png") != NULL);
    }
    CHECK(applist_load(tmp("/apps"), tmp("/bin"), list, 0, 2) == 2);
    CHECK(applist_load(tmp("/no-such-folder"), NULL, list, 0, APPLIST_MAX) == -1);
    CHECK(applist_load(tmp("/no-such-folder"), NULL, list, 3, APPLIST_MAX) == -1);
}

/* 2 つ目のフォルダ（後から入れたアプリ）を足す */
static void test_merge(void)
{
    MKDIR(tmp("/more"));
    MKDIR(tmp("/more-bin"));
    write_file(tmp("/more-bin/skjar-not-installed-anywhere" EXE), "");
    write_file(tmp("/more-bin/skjar-d" EXE), "");
    write_file(tmp("/more/d.app"), "name=Delta\nexec=skjar-d\norder=5\n");
    write_file(tmp("/more/b.app"), "name=Bravo\nexec=skjar-d\norder=90\n");     /* 同じ名前：先のものが残る */
    write_file(tmp("/more/missing.app"), "name=Missing\nexec=skjar-not-installed-anywhere\n");

    app_entry_t list[APPLIST_MAX];
    int n = applist_load(tmp("/apps"), tmp("/bin"), list, 0, APPLIST_MAX);
    CHECK(n == 4);
    n = applist_load(tmp("/more"), tmp("/more-bin"), list, n, APPLIST_MAX);
    CHECK(n == 5);
    if (n == 5) {
        CHECK(strcmp(list[0].name, "Delta") == 0);      /* 足したあとも order の順 */
        CHECK(strcmp(list[1].name, "Bravo") == 0);
        CHECK(list[1].order == 20);
        CHECK(strcmp(list[4].name, "Missing") == 0);
        CHECK(list[4].installed);                       /* 入っていなかったものは、入っているもので置き換える */
        CHECK(strstr(list[4].path, "more-bin") != NULL);
        CHECK(strstr(list[4].preview, "more") != NULL);
    }
    n = applist_load(tmp("/apps"), tmp("/bin"), list, 0, APPLIST_MAX);
    CHECK(applist_load(tmp("/more"), tmp("/more-bin"), list, n, n) == n);  /* いっぱいなら足さない */
    CHECK(strcmp(list[0].name, "Bravo") == 0);
}

int main(void)
{
    test_parse();
    test_split();
    test_load();
    test_merge();
    if (failures)
        return 1;
    printf("applist: ok\n");
    return 0;
}
