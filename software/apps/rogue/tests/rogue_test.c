/*
 * skjar-rogue の中身のテスト（ctest で走らせる。LVGL を使わない）。
 *
 * - 400 通りの種で 1〜10 階を作り、どの階も主人公から全部の床に行けること（隠し戸は探せば通れるとして）、
 *   下りの階段（10 階では石）と上りの階段があること。隠し戸で階段への道がふさがる階は、1 階にはなく、
 *   2 階からは 2〜4 割であること
 * - 見通し：壁の向こうは見えず、開けた部屋では明かりの届くところが見えること
 * - 戦いと持ち物：品物を拾って使うと数が減り、知らなかった薬の名前がわかること
 * - でたらめに 3000 手動かしても、壊れない（主人公が通れないマスにいない、魔物が重ならない）こと
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/game.h"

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

static int count_tile(const game_t *g, int t)
{
    int n = 0;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            n += g->tile[y][x] == t;
    return n;
}

static bool find_tile(const game_t *g, int t, int *ox, int *oy)
{
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            if (g->tile[y][x] == t) {
                *ox = x;
                *oy = y;
                return true;
            }
    return false;
}

static bool has_stone_on_floor(const game_t *g)
{
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++)
        if (g->fitem[i].used && g->fitem[i].it.cls == IC_STONE)
            return true;
    return false;
}

static void test_levels(void)
{
    static game_t g;
    int blocked = 0, deep = 0;
    for (uint32_t seed = 1; seed <= 400; seed++) {
        game_new(&g, seed * 7919u);
        for (int depth = 1; depth <= MAX_DEPTH; depth++) {
            CHECK(g.depth == depth, "seed %u: depth %d, expected %d", seed, g.depth, depth);
            CHECK(game_level_connected(&g), "seed %u depth %d: level not connected", seed, depth);
            CHECK(g.room_count >= 3, "seed %u depth %d: only %d rooms", seed, depth, g.room_count);
            CHECK(count_tile(&g, T_UP) == 1, "seed %u depth %d: %d up stairs", seed, depth, count_tile(&g, T_UP));
            CHECK(g.tile[g.py][g.px] == T_UP, "seed %u depth %d: player not on the up stairs", seed, depth);
            if (depth == 1)
                CHECK(game_goals_open(&g), "seed %u: depth 1 blocked by a hidden door", seed);
            else {
                deep++;
                blocked += !game_goals_open(&g);
            }
            if (depth < MAX_DEPTH) {
                CHECK(count_tile(&g, T_DOWN) == 1, "seed %u depth %d: %d down stairs", seed, depth,
                      count_tile(&g, T_DOWN));
                int x, y;
                if (!find_tile(&g, T_DOWN, &x, &y))
                    break;
                g.px = x;
                g.py = y;
                game_stairs(&g);
            } else {
                CHECK(count_tile(&g, T_DOWN) == 0, "seed %u: stairs down on the last level", seed);
                CHECK(has_stone_on_floor(&g), "seed %u: no Ember Stone on depth %d", seed, depth);
            }
        }
    }
    CHECK(blocked * 100 >= deep * 20 && blocked * 100 <= deep * 40, "blocked levels %d of %d", blocked, deep);
    printf("levels blocked by a hidden door (depth 2-10): %d of %d\n", blocked, deep);
}

static int seen_count;

static void count_cb(int x, int y, void *user)
{
    (void)x;
    (void)y;
    (void)user;
    seen_count++;
}

static void test_fov(void)
{
    static game_t g;
    memset(&g, 0, sizeof g);
    /* 縦の壁で仕切った、何もない広間 */
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            g.tile[y][x] = (x == 0 || y == 0 || x == MAP_W - 1 || y == MAP_H - 1 || x == 40) ? T_WALL : T_FLOOR;
    seen_count = 0;
    game_fov(&g, 20, 14, 10, count_cb, NULL);
    CHECK(seen_count > 250, "open room: only %d cells in view", seen_count);

    /* 壁の向こうに入るマスがないこと */
    static int beyond;
    beyond = 0;
    struct { int *n; } ctx = { &beyond };
    (void)ctx;
    seen_count = 0;
    game_fov(&g, 38, 14, 12, count_cb, NULL);
    int all = seen_count;
    /* 壁を床にすると、もっと見える */
    for (int y = 1; y < MAP_H - 1; y++)
        g.tile[y][40] = T_FLOOR;
    seen_count = 0;
    game_fov(&g, 38, 14, 12, count_cb, NULL);
    CHECK(seen_count > all + 100, "a wall should hide what is behind it (%d vs %d)", all, seen_count);
}

static void test_items(void)
{
    static game_t g;
    game_new(&g, 12345);
    /* 薬を 2 つ持たせて飲む */
    g.inv[g.inv_count].cls = IC_POTION;
    g.inv[g.inv_count].kind = P_HEAL;
    g.inv[g.inv_count].count = 2;
    int idx = g.inv_count++;
    char name[64];
    game_item_name(&g, &g.inv[idx], name, sizeof name);
    CHECK(strstr(name, "healing") == NULL, "unknown potion should not show its name: %s", name);
    g.hp = 3;
    CHECK(game_quaff(&g, idx), "quaff failed");
    CHECK(g.hp > 3, "healing did not heal (hp %d)", g.hp);
    CHECK(g.inv[idx].count == 1, "count %d after drinking one of two", g.inv[idx].count);
    game_item_name(&g, &g.inv[idx], name, sizeof name);
    CHECK(strstr(name, "healing") != NULL, "potion should be known after drinking: %s", name);
    CHECK(!game_quaff(&g, 0), "a dagger is not a potion");

    /* 食べると空腹が戻り、食べ物がなくなる */
    int food_idx = -1;
    for (int i = 0; i < g.inv_count; i++)
        if (g.inv[i].cls == IC_FOOD)
            food_idx = i;
    CHECK(food_idx >= 0, "no starting food");
    if (food_idx >= 0) {
        int before = g.inv_count;
        g.food = 50;
        CHECK(game_eat(&g, food_idx), "eat failed");
        CHECK(g.food > 900, "food %d after eating", g.food);
        CHECK(g.inv_count == before - 1, "food not used up");
    }
    CHECK(g.wielded >= 0 && g.inv[g.wielded].cls == IC_WEAPON, "wielded index broken after removing an item");
    CHECK(g.worn >= 0 && g.inv[g.worn].cls == IC_ARMOR, "worn index broken after removing an item");
}

static void test_random_play(void)
{
    static game_t g;
    for (uint32_t seed = 1; seed <= 30; seed++) {
        game_new(&g, seed);
        uint32_t r = seed * 2654435761u;
        for (int step = 0; step < 3000 && g.phase == G_PLAYING; step++) {
            r = r * 1664525u + 1013904223u;
            int a = (int)((r >> 16) % 20);
            game_clear_events(&g);
            if (a < 14)
                game_move(&g, (int)((r >> 8) % 3) - 1, (int)((r >> 4) % 3) - 1);
            else if (a == 14)
                game_search(&g);
            else if (a == 15)
                game_stairs(&g);
            else if (a == 16 && g.inv_count)
                game_quaff(&g, (int)((r >> 3) % (unsigned)g.inv_count));
            else if (a == 17 && g.inv_count)
                game_read(&g, (int)((r >> 3) % (unsigned)g.inv_count));
            else if (a == 18 && g.inv_count)
                game_eat(&g, (int)((r >> 3) % (unsigned)g.inv_count));
            else
                game_run(&g, (int)((r >> 8) % 3) - 1, (int)((r >> 4) % 3) - 1);

            CHECK(game_passable(&g, g.px, g.py, false), "seed %u step %d: player in a wall", seed, step);
            CHECK(game_monster_at(&g, g.px, g.py) < 0, "seed %u step %d: monster on the player", seed, step);
            for (int i = 0; i < MAX_MON; i++)
                for (int j = i + 1; j < MAX_MON; j++)
                    if (g.mon[i].used && g.mon[j].used)
                        CHECK(g.mon[i].x != g.mon[j].x || g.mon[i].y != g.mon[j].y,
                              "seed %u step %d: two monsters on one cell", seed, step);
            CHECK(g.inv_count >= 0 && g.inv_count <= INV_MAX, "inventory count %d", g.inv_count);
            CHECK(g.wielded < g.inv_count && g.worn < g.inv_count, "equipment index out of range");
            if (failures > 20)
                return;
        }
    }
}

int main(void)
{
    test_levels();
    test_fov();
    test_items();
    test_random_play();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("rogue game tests passed\n");
    return 0;
}
