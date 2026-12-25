/* keysound.c（キーを打ったときの音を作る）のテスト。鳴らす側（platform.h）は、ここのにせもの */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/keysound.h"
#include "platform.h"

static int failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

/* ---- にせものの platform ---- */

static char clicked[8][600];
static int clicks;

void platform_audio_click(const char *wav_path)
{
    if (clicks < 8)
        snprintf(clicked[clicks], sizeof clicked[0], "%s", wav_path);
    clicks++;
}

const char *platform_temp_dir(void)
{
    const char *t = getenv("TEMP");
    if (!t || !*t)
        t = getenv("TMPDIR");
    return t && *t ? t : "/tmp";
}

/* ---- テスト ---- */

#define MAX (KEYSOUND_RATE * 2)

static int peak_of(const int16_t *s, size_t n)
{
    int peak = 0;
    for (size_t i = 0; i < n; i++)
        if (abs(s[i]) > peak)
            peak = abs(s[i]);
    return peak;
}

static void test_render(void)
{
    static int16_t a[MAX], b[MAX];
    /* キー：0.11 秒。山は 0.8、始まりに近いところにあり、終わりは 0 */
    for (int st = 0; st < KEYSOUND_STYLES; st++) {
    size_t n = keysound_render(st, 0, a, MAX);
    CHECK(n == KEYSOUND_RATE * 110 / 1000);
    int peak = peak_of(a, n);
    CHECK(peak > 26000 && peak < 26300);
    CHECK(peak_of(a, KEYSOUND_RATE / 100) == peak);     /* 最初の 10 ms に山 */
    CHECK(a[n - 1] == 0);
    CHECK(peak_of(a + n - n / 4, n / 4) < peak / 8);    /* 終わりの 1/4 は静か */

    /* 何度作っても同じ。種類が違えば、違う音 */
    CHECK(keysound_render(st, 0, b, MAX) == n && memcmp(a, b, n * sizeof a[0]) == 0);
    for (int v = 1; v < KEYSOUND_VARIANTS; v++)
        CHECK(keysound_render(st, v, b, MAX) == n && memcmp(a, b, n * sizeof a[0]) != 0);
    /* 音の種類が違えば、違う音 */
    if (st > 0)
        CHECK(keysound_render(0, 0, b, MAX) == n && memcmp(a, b, n * sizeof a[0]) != 0);

    /* Enter：0.9 秒。ベルが 0.3 秒たっても鳴っている */
    size_t m = keysound_render(st, -1, b, MAX);
    CHECK(m == KEYSOUND_RATE * 900 / 1000);
    CHECK(peak_of(b, m) > 19500 && peak_of(b, m) < 19800);
    CHECK(peak_of(b + KEYSOUND_RATE * 3 / 10, KEYSOUND_RATE / 100) > 500);
    CHECK(b[m - 1] == 0);
    }

    /* 知らせのベル：1.8 秒。1 秒たっても余韻があり、終わりは 0 */
    size_t c = keysound_render_chime(a, MAX);
    CHECK(c == KEYSOUND_RATE * 1800 / 1000);
    CHECK(peak_of(a, c) > 19500 && peak_of(a, c) < 19800);
    CHECK(peak_of(a + KEYSOUND_RATE, KEYSOUND_RATE / 100) > 500);
    CHECK(a[c - 1] == 0);
    CHECK(keysound_render_chime(a, 100) == 100);

    /* 入れ物が小さければ、そこまで */
    CHECK(keysound_render(0, 0, b, 100) == 100);
}

static bool is_wav(const char *path, long *size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    char h[12] = "";
    bool ok = fread(h, 1, 12, f) == 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0;
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    fclose(f);
    return ok;
}

static void test_files(void)
{
    /* 作る前は鳴らさない */
    keysound_key();
    keysound_enter();
    keysound_chime();
    CHECK(clicks == 0);

    CHECK(keysound_init());
    /* キー：同じ種類を続けない */
    for (int i = 0; i < 8; i++)
        keysound_key();
    CHECK(clicks == 8);
    for (int i = 1; i < 8; i++)
        CHECK(strcmp(clicked[i], clicked[i - 1]) != 0);
    long size = 0;
    CHECK(is_wav(clicked[0], &size) && size == 44 + 2 * (KEYSOUND_RATE * 110 / 1000));

    clicks = 0;
    keysound_enter();
    CHECK(clicks == 1);
    char enter[600];
    snprintf(enter, sizeof enter, "%s", clicked[0]);
    CHECK(is_wav(enter, &size) && size == 44 + 2 * (KEYSOUND_RATE * 900 / 1000));

    /* 音の種類を変えると、別のファイルを鳴らす。範囲の外は無視 */
    keysound_set_style(2);
    keysound_set_style(KEYSOUND_STYLES);
    clicks = 0;
    keysound_enter();
    CHECK(clicks == 1 && strcmp(clicked[0], enter) != 0 && is_wav(clicked[0], &size));
    char enter2[600];
    snprintf(enter2, sizeof enter2, "%s", clicked[0]);

    /* 知らせのベル：1 回だけ鳴る */
    clicks = 0;
    keysound_chime();
    CHECK(clicks == 1 && is_wav(clicked[0], &size) && size == 44 + 2 * (KEYSOUND_RATE * 1800 / 1000));
    char chime[600];
    snprintf(chime, sizeof chime, "%s", clicked[0]);

    /* 片付けると、ファイルは消えて、鳴らさない */
    keysound_cleanup();
    CHECK(!is_wav(enter, &size) && !is_wav(enter2, &size) && !is_wav(chime, &size));
    clicks = 0;
    keysound_key();
    keysound_chime();
    CHECK(clicks == 0);
}

int main(void)
{
    test_render();
    test_files();
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("keysound: ok\n");
    return 0;
}
