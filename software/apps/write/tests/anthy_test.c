#include "../src/kkc.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed: %s\n", #expr); return 1; } } while (0)

int main(void)
{
    kkc_t k;
    kkc_init(&k, NULL);
    if (!kkc_open_anthy(&k))
        return 77;
    CHECK(!k.dict);
    const char *reading = "きょうはいいてんきです";
    CHECK(kkc_convert(&k, reading));
    CHECK(k.nseg >= 2);
    char out[2048], first[1024];
    CHECK(kkc_result(&k, out, sizeof out) > 0);
    puts(out);
    int len = k.seg[0].len;
    CHECK(len > 3);
    kkc_resize(&k, -1);
    CHECK(k.seg[0].len == len - 3);
    kkc_resize(&k, 1);
    CHECK(k.seg[0].len == len);
    CHECK(k.seg[0].count > 1);
    kkc_pick(&k, 1);
    snprintf(first, sizeof first, "%s", k.seg[0].cand[1]);
    kkc_focus(&k, 1);
    kkc_resize(&k, -1);
    CHECK(kkc_result(&k, out, sizeof out) > 0);
    CHECK(!strncmp(out, first, strlen(first)));
    CHECK(k.seg[k.nseg - 1].start + k.seg[k.nseg - 1].len == (int)strlen(reading));
    /* 実行ユーザーの学習履歴を変えずに取り消す。 */
    kkc_clear(&k);
    CHECK(!k.learn_dirty);
    CHECK(kkc_convert(&k, "にほんごのぶんしょうをかく"));
    CHECK(kkc_result(&k, out, sizeof out) > 0);
    puts(out);
    kkc_free(&k);
    CHECK(!k.anthy);
    return 0;
}
