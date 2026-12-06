/* runner.c のテスト：跳ぶ高さ、何もしないと当たること、自動で動かすと長く走れること（＝並びが無理でない） */
#include <stdio.h>
#include <stdlib.h>

#include "../src/runner.h"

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

static void test_jump(void)
{
    runner_t r;
    runner_init(&r, 1, 0);
    runner_start(&r);
    runner_jump(&r);
    float peak = 0;
    int air_ms = 0;
    while (runner_in_air(&r) && air_ms < 2000) {
        runner_update(&r, 4);
        air_ms += 4;
        if (r.y > peak)
            peak = r.y;
    }
    CHECK(peak > 170 && peak < 195, "peak %.1f", peak);
    CHECK(air_ms > 560 && air_ms < 720, "air %d ms", air_ms);

    /* 空中で跳んでも、もう一度は跳ばない */
    runner_jump(&r);
    runner_update(&r, 100);
    float y1 = r.y;
    runner_jump(&r);
    runner_update(&r, 4);
    CHECK(r.y < y1 + 10, "double jump");

    /* 空中でかがむと早く降りる */
    runner_init(&r, 1, 0);
    runner_start(&r);
    runner_jump(&r);
    runner_update(&r, 150);
    runner_duck(&r);
    int ms = 150;
    while (runner_in_air(&r) && ms < 2000) {
        runner_update(&r, 4);
        ms += 4;
    }
    CHECK(ms < 450, "fast fall took %d ms", ms);
    CHECK(runner_ducking(&r), "ducks after landing");
}

static void test_crash_without_input(void)
{
    runner_t r;
    runner_init(&r, 7, 0);
    CHECK(r.phase == RUN_READY, "ready");
    runner_update(&r, 1000);
    CHECK(runner_score(&r) == 0, "does not run before start");
    runner_start(&r);
    int ms = 0;
    while (r.phase == RUN_PLAYING && ms < 30000) {
        runner_update(&r, 16);
        ms += 16;
    }
    CHECK(r.phase == RUN_OVER, "never hit anything in 30 s");
    CHECK(r.hiscore == runner_score(&r) && r.hiscore > 0, "hiscore %d score %d", r.hiscore, runner_score(&r));

    /* やり直すと点は 0 からで、最高点は残る */
    int hi = r.hiscore;
    runner_start(&r);
    CHECK(runner_score(&r) == 0 && r.hiscore == hi && r.phase == RUN_PLAYING, "restart");
}

static void test_autopilot_survives(void)
{
    for (uint32_t seed = 1; seed <= 40; seed++) {
        runner_t r;
        runner_init(&r, seed * 2654435761u, 0);
        runner_start(&r);
        int ms = 0, gulls = 0;
        bool seen[RUN_MAX_OB] = {0};
        while (r.phase == RUN_PLAYING && ms < 180000) {
            runner_autopilot(&r);
            runner_update(&r, 16);
            ms += 16;
            for (int i = 0; i < RUN_MAX_OB; i++) {
                if (r.ob[i].used && r.ob[i].kind >= OB_GULL_LOW && !seen[i])
                    gulls++;
                seen[i] = r.ob[i].used && r.ob[i].kind >= OB_GULL_LOW;
            }
        }
        CHECK(r.phase == RUN_PLAYING, "seed %u: autopilot hit something at %d ms (score %d, speed %.0f)",
              (unsigned)seed, ms, runner_score(&r), r.speed);
        CHECK(gulls > 10, "seed %u: only %d gulls", (unsigned)seed, gulls);
    }
}

int main(void)
{
    test_jump();
    test_crash_without_input();
    test_autopilot_survives();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("runner: all tests passed\n");
    return 0;
}
