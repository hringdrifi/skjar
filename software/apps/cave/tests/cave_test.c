/* cave.c のテスト：押すと上がる・離すと落ちる、何もしないと当たる、自動で動かすと長く進める（＝通れる洞窟） */
#include <stdio.h>

#include "../src/cave.h"

static int failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fprintf(stderr, "\n");                          \
            failures++;                                     \
        }                                                   \
    } while (0)

static void test_hold(void)
{
    cave_t c;
    cave_init(&c, 1, 0);
    float y0 = c.y;
    cave_update(&c, 100, true);
    CHECK(c.y == y0 && cave_score(&c) == 0, "moved before start");
    cave_start(&c);
    cave_update(&c, 100, true);
    CHECK(c.y < y0, "hold must rise");
    for (int i = 0; i < 3; i++)
        cave_update(&c, 100, false);
    CHECK(c.vy > 0, "release must fall");
}

static void test_crash(bool held)
{
    cave_t c;
    cave_init(&c, 7, 0);
    cave_start(&c);
    int ms = 0;
    for (; c.phase == CAVE_PLAYING && ms < 5000; ms += 16)
        cave_update(&c, 16, held);
    CHECK(c.phase == CAVE_OVER, "held=%d: no crash", held);
    CHECK(c.hiscore == cave_score(&c) && c.hiscore > 0, "hiscore %d", c.hiscore);
    int hi = c.hiscore;
    cave_start(&c);
    CHECK(c.phase == CAVE_PLAYING && cave_score(&c) == 0 && c.hiscore == hi, "restart");
}

static void test_passable(void)
{
    for (uint32_t seed = 1; seed <= 100; seed++) {
        cave_t c;
        cave_init(&c, seed * 2654435761u, 0);
        cave_start(&c);
        int ms = 0, blocks = 0, last = 0;
        for (; c.phase == CAVE_PLAYING && ms < 180000; ms += 16) {
            cave_update(&c, 16, cave_autopilot(&c));
            for (int i = 0; i < CAVE_MAX_BLOCKS; i++)
                if (c.block[i].used && c.block[i].x > last) {
                    last = c.block[i].x;
                    blocks++;
                }
            for (int x = (int)c.dist; x < (int)c.dist + CAVE_SCREEN_W; x += CAVE_COL_W) {
                float top = cave_top(&c, (float)x), bottom = cave_bottom(&c, (float)x);
                if (top < 20 || bottom > 480 || bottom - top < 199) {
                    CHECK(false, "seed %u x %d: %.1f..%.1f", (unsigned)seed, x, top, bottom);
                    return;
                }
            }
        }
        CHECK(c.phase == CAVE_PLAYING, "seed %u: crashed at %d ms (score %d)", (unsigned)seed, ms, cave_score(&c));
        CHECK(blocks > 50, "seed %u: only %d blocks", (unsigned)seed, blocks);
    }
}

int main(void)
{
    test_hold();
    test_crash(false);
    test_crash(true);
    test_passable();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("cave: all tests passed\n");
    return 0;
}
