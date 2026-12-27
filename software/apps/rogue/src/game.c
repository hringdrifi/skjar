/*
 * skjar-rogue の中身。説明は game.h。
 */
#include "game.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- 表 ---- */

static const mon_info_t MON[M_KINDS] = {
    /* name           hp atk dmg   ac  xp spd  depth   flags */
    { "cave bat",      4, 1, 1, 3, 2,   2, 18, 1, 4,  MF_FLY | MF_ERRATIC },
    { "rat",           6, 1, 1, 3, 1,   2, 12, 1, 4,  0 },
    { "arctic fox",    9, 2, 1, 5, 2,   5, 15, 1, 5,  0 },
    { "raven",         8, 3, 1, 4, 3,   7, 18, 2, 6,  MF_FLY | MF_STEAL },
    { "glacier ooze", 18, 3, 1, 6, 0,  10,  8, 3, 7,  0 },
    { "draugr",       22, 5, 1, 8, 4,  20, 12, 4, 9,  MF_DRAIN },
    { "fire wisp",    14, 6, 2, 4, 5,  25, 15, 4, 10, MF_FLY | MF_ERRATIC | MF_GLOW | MF_FIRE },
    { "ice wraith",   28, 7, 2, 5, 5,  40, 12, 6, 10, MF_GLOW | MF_COLD },
    { "cave troll",   45, 8, 2, 6, 4,  60, 12, 6, 10, MF_REGEN },
    { "lava wyrm",    55, 9, 3, 5, 6,  90, 10, 8, 10, MF_GLOW | MF_FIRE },
};

static const struct { const char *name; int n, d, hit; } WEAPON[W_KINDS] = {
    { "dagger", 1, 5, 10 },
    { "hand axe", 1, 7, 0 },
    { "sword", 2, 4, 5 },
    { "war hammer", 2, 6, -10 },
};

static const struct { const char *name; int ac; } ARMOR[A_KINDS] = {
    { "leather armor", 2 },
    { "scale armor", 3 },
    { "chain mail", 5 },
    { "plate armor", 7 },
};

static const char *const POTION_NAME[P_KINDS] = {
    "healing", "greater healing", "strength", "sickness", "confusion", "seeing",
};

static const char *const SCROLL_NAME[S_KINDS] = {
    "mapping", "teleport", "sharpness", "hardening", "slumber", "dread",
};

static const struct { const char *name; uint32_t rgb; } POTION_LOOK[POTION_LOOKS] = {
    { "amber", 0xE89A2C }, { "crimson", 0xC8283C }, { "azure", 0x3C8CE8 }, { "emerald", 0x2CB45A },
    { "violet", 0x9A50D8 }, { "milky", 0xE4E0D4 }, { "smoky", 0x6C6A74 }, { "golden", 0xF2D040 },
    { "rose", 0xF27AA8 }, { "teal", 0x2AB4AA },
};

static const char *const SYLLABLE[] = {
    "ka", "vel", "thor", "um", "ri", "hal", "skj", "ar", "nok", "el", "ba", "dur", "mi", "fen", "ros", "ul",
};

static const int XP_NEXT[] = { 10, 25, 50, 100, 200, 400, 800, 1600, 3200, 6400, 999999 };

/* ---- 乱数 ---- */

static uint32_t rnd32(game_t *g)
{
    /* xorshift32 */
    uint32_t x = g->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g->rng = x ? x : 0x9E3779B9u;
    return g->rng;
}

static int rnd(game_t *g, int n)
{
    return n <= 1 ? 0 : (int)(rnd32(g) % (uint32_t)n);
}

static int range(game_t *g, int lo, int hi)
{
    return lo + rnd(g, hi - lo + 1);
}

static int roll(game_t *g, int n, int d)
{
    int s = 0;
    for (int i = 0; i < n; i++)
        s += 1 + rnd(g, d);
    return s;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int iabs(int v)
{
    return v < 0 ? -v : v;
}

static int cheb(int x0, int y0, int x1, int y1)
{
    int dx = iabs(x1 - x0), dy = iabs(y1 - y0);
    return dx > dy ? dx : dy;
}

static bool in_map(int x, int y)
{
    return x >= 0 && y >= 0 && x < MAP_W && y < MAP_H;
}

/* ---- 伝言と知らせ ---- */

static void msg(game_t *g, const char *fmt, ...)
{
    for (int i = MSG_LINES - 1; i > 0; i--) {
        memcpy(g->msg[i], g->msg[i - 1], MSG_LEN);
        g->msg_turn[i] = g->msg_turn[i - 1];
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->msg[0], MSG_LEN, fmt, ap);
    va_end(ap);
    /* 文の頭を大文字に（拾ったときの「c) ...」の英字は、持ち物の英字なのでそのまま） */
    if (g->msg[0][0] >= 'a' && g->msg[0][0] <= 'z' && g->msg[0][1] != ')')
        g->msg[0][0] = (char)(g->msg[0][0] - 'a' + 'A');
    g->msg_turn[0] = g->turn;
    g->msg_serial++;
}

static void event(game_t *g, event_type_t type, int x, int y, int value, int kind)
{
    if (g->ev_count >= MAX_EVENTS)
        return;
    game_event_t *e = &g->ev[g->ev_count++];
    e->type = type;
    e->x = x;
    e->y = y;
    e->value = value;
    e->kind = kind;
    e->from_x = x;
    e->from_y = y;
}

void game_clear_events(game_t *g)
{
    g->ev_count = 0;
}

/* ---- 地図の性質 ---- */

bool game_opaque(const game_t *g, int x, int y)
{
    if (!in_map(x, y))
        return true;
    int t = g->tile[y][x];
    return t == T_ROCK || t == T_WALL || t == T_SECRET;
}

bool game_passable(const game_t *g, int x, int y, bool fire)
{
    if (!in_map(x, y))
        return false;
    switch (g->tile[y][x]) {
    case T_FLOOR: case T_CORRIDOR: case T_DOOR: case T_DOWN: case T_UP: case T_WATER:
        return true;
    case T_LAVA:
        return fire;
    default:
        return false;
    }
}

/* (x, y) から (x + dx, y + dy) へ 1 歩動けるか（地形だけ。斜めには戸口を出入りできない） */
bool game_can_step(const game_t *g, int x, int y, int dx, int dy, bool fire)
{
    if (!game_passable(g, x + dx, y + dy, fire))
        return false;
    if (dx && dy && (g->tile[y][x] == T_DOOR || g->tile[y + dy][x + dx] == T_DOOR))
        return false;
    return true;
}

int game_monster_at(const game_t *g, int x, int y)
{
    for (int i = 0; i < MAX_MON; i++)
        if (g->mon[i].used && g->mon[i].x == x && g->mon[i].y == y)
            return i;
    return -1;
}

int game_item_at(const game_t *g, int x, int y)
{
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++)
        if (g->fitem[i].used && g->fitem[i].x == x && g->fitem[i].y == y)
            return i;
    return -1;
}

/* ---- 見通し（再帰の影落とし。8 つの八分円に分けて走査する） ---- */

static void cast(const game_t *g, int cx, int cy, int row, float start, float end, int radius,
                 int xx, int xy, int yx, int yy, fov_cb_t cb, void *user)
{
    if (start < end)
        return;
    float new_start = 0.0f;
    for (int j = row; j <= radius; j++) {
        int dy = -j;
        bool blocked = false;
        for (int dx = -j; dx <= 0; dx++) {
            int X = cx + dx * xx + dy * xy, Y = cy + dx * yx + dy * yy;
            float l_slope = (dx - 0.5f) / (dy + 0.5f), r_slope = (dx + 0.5f) / (dy - 0.5f);
            if (start < r_slope)
                continue;
            if (end > l_slope)
                break;
            if (dx * dx + dy * dy <= radius * radius + radius && in_map(X, Y))
                cb(X, Y, user);
            bool opaque = game_opaque(g, X, Y);
            if (blocked) {
                if (opaque) {
                    new_start = r_slope;
                } else {
                    blocked = false;
                    start = new_start;
                }
            } else if (opaque && j < radius) {
                blocked = true;
                cast(g, cx, cy, j + 1, start, l_slope, radius, xx, xy, yx, yy, cb, user);
                new_start = r_slope;
            }
        }
        if (blocked)
            break;
    }
}

void game_fov(const game_t *g, int cx, int cy, int radius, fov_cb_t cb, void *user)
{
    static const int M[4][8] = {
        { 1, 0, 0, -1, -1, 0, 0, 1 },
        { 0, 1, -1, 0, 0, -1, 1, 0 },
        { 0, 1, 1, 0, 0, -1, -1, 0 },
        { 1, 0, 0, 1, -1, 0, 0, -1 },
    };
    if (!in_map(cx, cy))
        return;
    cb(cx, cy, user);
    for (int o = 0; o < 8; o++)
        cast(g, cx, cy, 1, 1.0f, 0.0f, radius, M[0][o], M[1][o], M[2][o], M[3][o], cb, user);
}

/* ---- 明るさと視界 ---- */

typedef struct {
    game_t *g;
    int cx, cy, radius, power;
} light_ctx_t;

static void add_light(int x, int y, void *user)
{
    light_ctx_t *c = user;
    int dx = x - c->cx, dy = y - c->cy;
    int d2 = dx * dx + dy * dy, r2 = (c->radius + 1) * (c->radius + 1);
    if (d2 >= r2)
        return;
    int v = c->g->light[y][x] + c->power * (r2 - d2) / r2;
    c->g->light[y][x] = (uint8_t)(v > 255 ? 255 : v);
}

static void light_source(game_t *g, int x, int y, int radius, int power)
{
    light_ctx_t c = { g, x, y, radius, power };
    game_fov(g, x, y, radius, add_light, &c);
}

static void see_cell(int x, int y, void *user)
{
    game_t *g = user;
    if (g->light[y][x] >= 20 || cheb(x, y, g->px, g->py) <= 1)
        g->flags[y][x] |= CF_VISIBLE | CF_SEEN;
}

static void update_vision(game_t *g)
{
    memset(g->light, 0, sizeof g->light);
    light_source(g, g->px, g->py, TORCH_RADIUS, 255);
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            if (g->tile[y][x] == T_BRAZIER)
                light_source(g, x, y, BRAZIER_RADIUS, 230);
            else if (g->tile[y][x] == T_LAVA)
                light_source(g, x, y, 2, 140);
        }
    for (int i = 0; i < MAX_MON; i++)
        if (g->mon[i].used && (MON[g->mon[i].kind].flags & MF_GLOW))
            light_source(g, g->mon[i].x, g->mon[i].y, 3, 200);
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++)
        if (g->fitem[i].used && g->fitem[i].it.cls == IC_STONE)
            light_source(g, g->fitem[i].x, g->fitem[i].y, 3, 220);

    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            g->flags[y][x] &= (uint8_t)~CF_VISIBLE;
    game_fov(g, g->px, g->py, SIGHT_RADIUS, see_cell, g);
}

/* ---- 階を作る ---- */

static void fill(game_t *g, int x0, int y0, int x1, int y1, int t)
{
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            if (in_map(x, y))
                g->tile[y][x] = (uint8_t)t;
}

static void make_room(game_t *g, int lx, int ly, int lw, int lh)
{
    if (g->room_count >= MAX_ROOMS)
        return;
    /* 葉の中に、まわりを 1 マスあけて置く（兄弟の部屋の間に、通路のすき間ができる） */
    int maxw = lw - 2 < 15 ? lw - 2 : 15, maxh = lh - 2 < 9 ? lh - 2 : 9;
    int w = range(g, 5 + (maxw > 8), maxw), h = range(g, 5, maxh);
    int x = lx + 1 + rnd(g, lw - 2 - w + 1), y = ly + 1 + rnd(g, lh - 2 - h + 1);
    room_t *r = &g->room[g->room_count++];
    r->x = x;
    r->y = y;
    r->w = w;
    r->h = h;
    r->lit = rnd(g, 100) >= g->depth * 7;
    fill(g, x, y, x + w - 1, y + h - 1, T_WALL);
    fill(g, x + 1, y + 1, x + w - 2, y + h - 2, T_FLOOR);
}

static void carve(game_t *g, int x, int y)
{
    if (in_map(x, y) && g->tile[y][x] == T_ROCK)
        g->tile[y][x] = T_CORRIDOR;
}

static void carve_line(game_t *g, int x0, int y0, int x1, int y1)
{
    int dx = x1 > x0 ? 1 : x1 < x0 ? -1 : 0, dy = y1 > y0 ? 1 : y1 < y0 ? -1 : 0;
    for (int x = x0, y = y0;; x += dx, y += dy) {
        carve(g, x, y);
        if (x == x1 && y == y1)
            break;
    }
}

/* 部屋 a（左か上）と b（右か下）を、間のすき間を通る通路でつなぐ */
static void connect_rooms(game_t *g, const room_t *a, const room_t *b, bool vertical_split)
{
    if (vertical_split) {
        int ya = range(g, a->y + 2, a->y + a->h - 3), yb = range(g, b->y + 2, b->y + b->h - 3);
        int ax = a->x + a->w - 1, bx = b->x;
        int mid = range(g, ax + 1, bx - 1);
        g->tile[ya][ax] = T_DOOR;
        g->tile[yb][bx] = T_DOOR;
        carve_line(g, ax + 1, ya, mid, ya);
        carve_line(g, mid, ya, mid, yb);
        carve_line(g, mid, yb, bx - 1, yb);
    } else {
        int xa = range(g, a->x + 2, a->x + a->w - 3), xb = range(g, b->x + 2, b->x + b->w - 3);
        int ay = a->y + a->h - 1, by = b->y;
        int mid = range(g, ay + 1, by - 1);
        g->tile[ay][xa] = T_DOOR;
        g->tile[by][xb] = T_DOOR;
        carve_line(g, xa, ay + 1, xa, mid);
        carve_line(g, xa, mid, xb, mid);
        carve_line(g, xb, mid, xb, by - 1);
    }
}

/* 葉なら部屋を 1 つ作る。割るなら両側を作ってからつなぐ。作った部屋の番号は [first, room_count) */
static void bsp(game_t *g, int x, int y, int w, int h, int level)
{
    bool can_v = w >= 16, can_h = h >= 14;
    bool stop = !can_v && !can_h;
    if (!stop && level >= 3 && rnd(g, 100) < 35)
        stop = true;
    if (stop || g->room_count >= MAX_ROOMS - 1) {
        make_room(g, x, y, w, h);
        return;
    }
    bool vertical = can_v && (!can_h || w * 10 > h * 22 || (w * 10 > h * 14 && rnd(g, 2)));
    int first = g->room_count;
    if (vertical) {
        int s = range(g, 8, w - 8);
        bsp(g, x, y, s, h, level + 1);
        int mid = g->room_count;
        bsp(g, x + s, y, w - s, h, level + 1);
        /* 左の部屋で右の壁がいちばん右のもの、右の部屋で左の壁がいちばん左のもの */
        int a = first, b = mid;
        for (int i = first; i < mid; i++)
            if (g->room[i].x + g->room[i].w > g->room[a].x + g->room[a].w)
                a = i;
        for (int i = mid; i < g->room_count; i++)
            if (g->room[i].x < g->room[b].x)
                b = i;
        if (mid > first && g->room_count > mid)
            connect_rooms(g, &g->room[a], &g->room[b], true);
    } else {
        int s = range(g, 7, h - 7);
        bsp(g, x, y, w, s, level + 1);
        int mid = g->room_count;
        bsp(g, x, y + s, w, h - s, level + 1);
        int a = first, b = mid;
        for (int i = first; i < mid; i++)
            if (g->room[i].y + g->room[i].h > g->room[a].y + g->room[a].h)
                a = i;
        for (int i = mid; i < g->room_count; i++)
            if (g->room[i].y < g->room[b].y)
                b = i;
        if (mid > first && g->room_count > mid)
            connect_rooms(g, &g->room[a], &g->room[b], false);
    }
}

static void decorate_room(game_t *g, room_t *r)
{
    int x0 = r->x + 1, y0 = r->y + 1, x1 = r->x + r->w - 2, y1 = r->y + r->h - 2;
    /* 溶岩の池（深い階、大きい部屋）。壁ぞいに 1 マスの床を残して、戸口から戸口へ必ず行けるようにする */
    if (g->depth >= 4 && r->w >= 9 && r->h >= 7 && rnd(g, 100) < 30) {
        int cx = range(g, x0 + 2, x1 - 2), cy = range(g, y0 + 2, y1 - 2);
        int n = range(g, 6, (r->w - 4) * (r->h - 4) * 2 / 3);
        for (int i = 0; i < n; i++) {
            if (cx >= x0 + 1 && cx <= x1 - 1 && cy >= y0 + 1 && cy <= y1 - 1)
                g->tile[cy][cx] = T_LAVA;
            cx = clampi(cx + range(g, -1, 1), x0 + 1, x1 - 1);
            cy = clampi(cy + range(g, -1, 1), y0 + 1, y1 - 1);
        }
    } else if (rnd(g, 100) < 22) {
        /* 浅い水たまり（通れる） */
        int cx = range(g, x0, x1), cy = range(g, y0, y1);
        int n = range(g, 4, 14);
        for (int i = 0; i < n; i++) {
            g->tile[cy][cx] = T_WATER;
            cx = clampi(cx + range(g, -1, 1), x0, x1);
            cy = clampi(cy + range(g, -1, 1), y0, y1);
        }
    }
    /* 明るい部屋：向かい合う角に火鉢（戸口は角から 2 マス以上離してあるので、ふさがない） */
    if (r->lit) {
        if (rnd(g, 2)) {
            g->tile[y0][x0] = T_BRAZIER;
            g->tile[y1][x1] = T_BRAZIER;
        } else {
            g->tile[y0][x1] = T_BRAZIER;
            g->tile[y1][x0] = T_BRAZIER;
        }
        for (int y = r->y; y < r->y + r->h; y++)
            for (int x = r->x; x < r->x + r->w; x++)
                g->flags[y][x] |= CF_LIT_ROOM;
    }
}

/* 部屋 r の中の、何もない床を 1 つ選ぶ */
static bool free_floor_in(game_t *g, const room_t *r, int *ox, int *oy)
{
    for (int tries = 0; tries < 60; tries++) {
        int x = range(g, r->x + 1, r->x + r->w - 2), y = range(g, r->y + 1, r->y + r->h - 2);
        if (g->tile[y][x] != T_FLOOR && g->tile[y][x] != T_WATER)
            continue;
        if (game_monster_at(g, x, y) >= 0 || game_item_at(g, x, y) >= 0 || (x == g->px && y == g->py))
            continue;
        *ox = x;
        *oy = y;
        return true;
    }
    return false;
}

static int room_of(const game_t *g, int x, int y)
{
    for (int i = 0; i < g->room_count; i++) {
        const room_t *r = &g->room[i];
        if (x > r->x && x < r->x + r->w - 1 && y > r->y && y < r->y + r->h - 1)
            return i;
    }
    return -1;
}

static void place_item(game_t *g, int x, int y, item_t it)
{
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++)
        if (!g->fitem[i].used) {
            g->fitem[i].used = true;
            g->fitem[i].x = x;
            g->fitem[i].y = y;
            g->fitem[i].it = it;
            return;
        }
}

static item_t random_item(game_t *g)
{
    item_t it = { IC_FOOD, 0, 1, 0 };
    int r = rnd(g, 100);
    if (r < 16) {
        it.cls = IC_FOOD;
        it.kind = rnd(g, 3) == 0;       /* 0 は干し魚、1 はパン */
    } else if (r < 48) {
        it.cls = IC_POTION;
        static const int w[P_KINDS] = { 30, 10, 12, 14, 14, 20 };
        int s = rnd(g, 100), k = 0;
        while (s >= w[k]) s -= w[k++];
        it.kind = k;
    } else if (r < 78) {
        it.cls = IC_SCROLL;
        static const int w[S_KINDS] = { 22, 20, 14, 14, 15, 15 };
        int s = rnd(g, 100), k = 0;
        while (s >= w[k]) s -= w[k++];
        it.kind = k;
    } else if (r < 89) {
        it.cls = IC_WEAPON;
        it.kind = rnd(g, 10) < 2 + g->depth / 2 ? range(g, 2, 3) : range(g, 0, 2);
        it.ench = rnd(g, 4) == 0 ? -1 : rnd(g, 3) == 0 ? range(g, 1, 1 + g->depth / 4) : 0;
    } else {
        it.cls = IC_ARMOR;
        it.kind = clampi(rnd(g, 2 + g->depth / 3), 0, A_KINDS - 1);
        it.ench = rnd(g, 4) == 0 ? -1 : rnd(g, 3) == 0 ? range(g, 1, 1 + g->depth / 4) : 0;
    }
    return it;
}

static mon_kind_t random_monster(game_t *g)
{
    mon_kind_t list[M_KINDS];
    int n = 0;
    for (int k = 0; k < M_KINDS; k++)
        if (g->depth >= MON[k].min_depth && g->depth <= MON[k].max_depth)
            list[n++] = (mon_kind_t)k;
    return n ? list[rnd(g, n)] : M_RAT;
}

static void spawn_monster(game_t *g, mon_kind_t k, int x, int y, bool awake)
{
    for (int i = 0; i < MAX_MON; i++)
        if (!g->mon[i].used) {
            monster_t *m = &g->mon[i];
            memset(m, 0, sizeof *m);
            m->used = true;
            m->kind = k;
            m->x = x;
            m->y = y;
            m->max_hp = m->hp = MON[k].hp + rnd(g, MON[k].hp / 4 + 1);
            m->awake = awake;
            m->energy = rnd(g, 12);
            m->id = ++g->next_mon_id;
            return;
        }
}

static void fill_unreachable(game_t *g);
static void hide_doors(game_t *g);

/* up：上ってきた（主人公を下りの階段に置く） */
static void new_level(game_t *g, bool up)
{
    memset(g->tile, T_ROCK, sizeof g->tile);
    memset(g->flags, 0, sizeof g->flags);
    memset(g->mon, 0, sizeof g->mon);
    memset(g->fitem, 0, sizeof g->fitem);
    g->room_count = 0;

    bsp(g, 0, 0, MAP_W, MAP_H, 0);

    for (int i = 0; i < g->room_count; i++)
        decorate_room(g, &g->room[i]);

    /* 始めの部屋と、いちばん遠い部屋 */
    int start = rnd(g, g->room_count), far = start, best = -1;
    for (int i = 0; i < g->room_count; i++) {
        int d = iabs(g->room[i].x - g->room[start].x) + iabs(g->room[i].y - g->room[start].y);
        if (d > best) {
            best = d;
            far = i;
        }
    }
    int x, y;
    g->px = g->py = -1;
    if (!free_floor_in(g, &g->room[start], &x, &y)) {
        x = g->room[start].x + 1;       /* 床が見つからないことはまずないが、念のため */
        y = g->room[start].y + 2;
    }
    g->tile[y][x] = up ? T_DOWN : T_UP;
    g->px = x;
    g->py = y;
    fill_unreachable(g);
    /* もう 1 つの階段は別の部屋（行き止まりの階にならないよう、遠い部屋を選びやすく） */
    int other = rnd(g, 2) ? far : rnd(g, g->room_count);
    if (other == start)
        other = far;
    if (free_floor_in(g, &g->room[other], &x, &y)) {
        if (up)
            g->tile[y][x] = T_UP;
        else if (g->depth < MAX_DEPTH)
            g->tile[y][x] = T_DOWN;
    }
    if (g->depth == MAX_DEPTH && !g->has_stone && free_floor_in(g, &g->room[far], &x, &y)) {
        item_t stone = { IC_STONE, 0, 1, 0 };
        place_item(g, x, y, stone);
    }
    hide_doors(g);

    /* 品物と金 */
    int items = range(g, 3, 6), golds = range(g, 2, 4);
    for (int i = 0; i < items + golds; i++) {
        const room_t *r = &g->room[rnd(g, g->room_count)];
        if (!free_floor_in(g, r, &x, &y))
            continue;
        item_t it = random_item(g);
        if (i >= items) {
            it.cls = IC_GOLD;
            it.count = range(g, 2, 12 + g->depth * 8);
        }
        place_item(g, x, y, it);
    }
    /* 食べ物が足りなくなりすぎないように */
    if (rnd(g, 100) < 55 && free_floor_in(g, &g->room[rnd(g, g->room_count)], &x, &y)) {
        item_t f = { IC_FOOD, 0, 1, 0 };
        place_item(g, x, y, f);
    }

    /* 魔物（始めの部屋には置かない） */
    int mons = 4 + g->depth / 2 + rnd(g, 3);
    for (int i = 0; i < mons; i++) {
        int ri = rnd(g, g->room_count);
        if (ri == start)
            continue;
        if (free_floor_in(g, &g->room[ri], &x, &y))
            spawn_monster(g, random_monster(g), x, y, rnd(g, 100) < 35);
    }
    update_vision(g);
}

/* ---- 名前 ---- */

const mon_info_t *game_mon_info(mon_kind_t k)
{
    return &MON[k];
}

const char *game_potion_look_name(int look)
{
    return POTION_LOOK[look % POTION_LOOKS].name;
}

uint32_t game_potion_look_rgb(int look)
{
    return POTION_LOOK[look % POTION_LOOKS].rgb;
}

const char *game_item_name(const game_t *g, const item_t *it, char *buf, size_t n)
{
    bool many = it->count > 1;
    switch (it->cls) {
    case IC_GOLD:
        snprintf(buf, n, "%d gold", it->count);
        break;
    case IC_FOOD: {
        const char *what = it->kind == 0 ? "dried fish" : many ? "rye breads" : "rye bread";
        if (many)
            snprintf(buf, n, "%d %s", it->count, what);
        else
            snprintf(buf, n, "%s", what);
        break;
    }
    case IC_POTION: {
        bool known = g->known_potion[it->kind];
        const char *word = known ? POTION_NAME[it->kind] : POTION_LOOK[g->potion_look[it->kind]].name;
        if (known && many)
            snprintf(buf, n, "%d potions of %s", it->count, word);
        else if (known)
            snprintf(buf, n, "potion of %s", word);
        else if (many)
            snprintf(buf, n, "%d %s potions", it->count, word);
        else
            snprintf(buf, n, "%s potion", word);
        break;
    }
    case IC_SCROLL: {
        bool known = g->known_scroll[it->kind];
        const char *word = known ? SCROLL_NAME[it->kind] : g->scroll_title[it->kind];
        if (known && many)
            snprintf(buf, n, "%d scrolls of %s", it->count, word);
        else if (known)
            snprintf(buf, n, "scroll of %s", word);
        else if (many)
            snprintf(buf, n, "%d scrolls '%s'", it->count, word);
        else
            snprintf(buf, n, "scroll '%s'", word);
        break;
    }
    case IC_WEAPON:
        snprintf(buf, n, "%+d %s", it->ench, WEAPON[it->kind].name);
        break;
    case IC_ARMOR:
        snprintf(buf, n, "%+d %s", it->ench, ARMOR[it->kind].name);
        break;
    case IC_STONE:
        snprintf(buf, n, "the Ember Stone");
        break;
    }
    return buf;
}

int game_armor(const game_t *g)
{
    if (g->worn < 0)
        return 0;
    const item_t *a = &g->inv[g->worn];
    int v = ARMOR[a->kind].ac + a->ench;
    return v < 0 ? 0 : v;
}

int game_xp_next(const game_t *g)
{
    return XP_NEXT[clampi(g->level - 1, 0, (int)(sizeof XP_NEXT / sizeof XP_NEXT[0]) - 1)];
}

int game_score(const game_t *g)
{
    return g->gold + g->max_depth * 100 + g->xp + (g->phase == G_WON ? 5000 : 0);
}

const char *game_hunger(const game_t *g)
{
    if (g->food <= 0)
        return "Starving";
    if (g->food < 100)
        return "Weak";
    if (g->food < 300)
        return "Hungry";
    return "";
}

/* ---- 始める ---- */

void game_new(game_t *g, uint32_t seed)
{
    memset(g, 0, sizeof *g);
    g->rng = seed ? seed : 1;
    for (int i = 0; i < 8; i++)
        rnd32(g);
    g->phase = G_PLAYING;
    g->depth = g->max_depth = 1;
    g->hp = g->max_hp = 16;
    g->str = g->max_str = 12;
    g->level = 1;
    g->food = 1500;
    g->wielded = g->worn = -1;

    /* 薬の色と巻物の題を、ゲームごとに決める */
    int looks[POTION_LOOKS];
    for (int i = 0; i < POTION_LOOKS; i++)
        looks[i] = i;
    for (int i = POTION_LOOKS - 1; i > 0; i--) {
        int j = rnd(g, i + 1), t = looks[i];
        looks[i] = looks[j];
        looks[j] = t;
    }
    for (int i = 0; i < P_KINDS; i++)
        g->potion_look[i] = looks[i];
    for (int i = 0; i < S_KINDS; i++) {
        int n = (int)(sizeof SYLLABLE / sizeof SYLLABLE[0]);
        snprintf(g->scroll_title[i], sizeof g->scroll_title[i], "%s%s %s%s", SYLLABLE[rnd(g, n)],
                 SYLLABLE[rnd(g, n)], SYLLABLE[rnd(g, n)], SYLLABLE[rnd(g, n)]);
        for (int j = 0; j < i; j++)
            if (strcmp(g->scroll_title[i], g->scroll_title[j]) == 0) {
                i--;    /* 同じ題になったら作り直す */
                break;
            }
    }

    item_t dagger = { IC_WEAPON, W_DAGGER, 1, 0 }, leather = { IC_ARMOR, A_LEATHER, 1, 0 };
    item_t fish = { IC_FOOD, 0, 1, 0 };
    g->inv[0] = dagger;
    g->inv[1] = leather;
    g->inv[2] = fish;
    g->inv_count = 3;
    g->wielded = 0;
    g->worn = 1;

    new_level(g, false);
    msg(g, "You descend into the lava caves beneath the glacier.");
    msg(g, "Bring back the Ember Stone from depth %d.  Press ? for keys.", MAX_DEPTH);
}

/* ---- 持ち物 ---- */

static bool stackable(const item_t *it)
{
    return it->cls == IC_POTION || it->cls == IC_SCROLL || it->cls == IC_FOOD;
}

static int inv_add(game_t *g, item_t it)
{
    if (stackable(&it))
        for (int i = 0; i < g->inv_count; i++)
            if (g->inv[i].cls == it.cls && g->inv[i].kind == it.kind) {
                g->inv[i].count += it.count;
                return i;
            }
    if (g->inv_count >= INV_MAX)
        return -1;
    g->inv[g->inv_count] = it;
    return g->inv_count++;
}

/* 1 つ減らす（なくなったら詰めて、持っている・着ている番号を直す） */
static void inv_use_one(game_t *g, int idx)
{
    if (--g->inv[idx].count > 0)
        return;
    for (int i = idx; i < g->inv_count - 1; i++)
        g->inv[i] = g->inv[i + 1];
    g->inv_count--;
    if (g->wielded == idx)
        g->wielded = -1;
    else if (g->wielded > idx)
        g->wielded--;
    if (g->worn == idx)
        g->worn = -1;
    else if (g->worn > idx)
        g->worn--;
}

static void pick_up(game_t *g)
{
    int i = game_item_at(g, g->px, g->py);
    if (i < 0)
        return;
    item_t it = g->fitem[i].it;
    char name[64];
    if (it.cls == IC_GOLD) {
        g->gold += it.count;
        g->fitem[i].used = false;
        msg(g, "You pick up %d gold.", it.count);
        event(g, EV_PICKUP, g->px, g->py, it.count, IC_GOLD);
        return;
    }
    int slot = inv_add(g, it);
    if (slot < 0) {
        msg(g, "You see %s here, but your pack is full.", game_item_name(g, &it, name, sizeof name));
        return;
    }
    g->fitem[i].used = false;
    msg(g, "%c) %s", 'a' + slot, game_item_name(g, &g->inv[slot], name, sizeof name));
    event(g, EV_PICKUP, g->px, g->py, 0, it.cls);
    if (it.cls == IC_STONE) {
        g->has_stone = true;
        msg(g, "The Ember Stone is warm in your hand.  Now climb back up!");
    }
}

/* ---- 戦い ---- */

static void gain_xp(game_t *g, int xp)
{
    g->xp += xp;
    while (g->xp >= game_xp_next(g)) {
        g->level++;
        int gain = roll(g, 1, 6) + 2;
        g->max_hp += gain;
        g->hp += gain;
        msg(g, "Welcome to level %d!", g->level);
        event(g, EV_LEVEL_UP, g->px, g->py, g->level, 0);
    }
}

static void kill_monster(game_t *g, int i)
{
    monster_t *m = &g->mon[i];
    msg(g, "You defeat the %s.", MON[m->kind].name);
    event(g, EV_KILL, m->x, m->y, 0, m->kind);
    m->used = false;
    gain_xp(g, MON[m->kind].xp);
}

static void attack(game_t *g, int i)
{
    monster_t *m = &g->mon[i];
    const mon_info_t *mi = &MON[m->kind];
    int ench = 0, wn = 1, wd = 3, whit = 0;     /* 素手 */
    if (g->wielded >= 0) {
        const item_t *w = &g->inv[g->wielded];
        ench = w->ench;
        wn = WEAPON[w->kind].n;
        wd = WEAPON[w->kind].d;
        whit = WEAPON[w->kind].hit;
    }
    m->awake = true;
    int chance = clampi(72 + whit + ench * 5 + g->level * 2 - mi->ac * 5, 15, 95);
    if (rnd(g, 100) >= chance) {
        msg(g, "You miss the %s.", mi->name);
        event(g, EV_MISS, m->x, m->y, 0, m->kind);
        return;
    }
    int dmg = roll(g, wn, wd) + ench + (g->str > 12 ? (g->str - 12) / 2 : g->str < 10 ? -1 : 0);
    if (g->food < 100)
        dmg--;
    if (dmg < 1)
        dmg = 1;
    m->hp -= dmg;
    event(g, EV_HIT, m->x, m->y, dmg, m->kind);
    if (m->hp <= 0)
        kill_monster(g, i);
    else
        msg(g, "You hit the %s.", mi->name);
}

static void hurt_player(game_t *g, int dmg, const char *cause, int fx, int fy)
{
    g->hp -= dmg;
    event(g, EV_HURT, g->px, g->py, dmg, 0);
    g->ev[g->ev_count - 1].from_x = fx;
    g->ev[g->ev_count - 1].from_y = fy;
    if (g->hp <= 0 && g->phase == G_PLAYING) {
        g->hp = 0;
        g->phase = G_DEAD;
        snprintf(g->death_cause, sizeof g->death_cause, "%s on depth %d", cause, g->depth);
        msg(g, "You die...");
        event(g, EV_DIE, g->px, g->py, 0, 0);
    }
}

static void monster_attack(game_t *g, int i)
{
    monster_t *m = &g->mon[i];
    const mon_info_t *mi = &MON[m->kind];
    int chance = clampi(45 + mi->atk * 4 - game_armor(g) * 5, 5, 90);
    if (rnd(g, 100) >= chance) {
        msg(g, "The %s misses.", mi->name);
        event(g, EV_DODGE, g->px, g->py, 0, m->kind);
        g->ev[g->ev_count - 1].from_x = m->x;
        g->ev[g->ev_count - 1].from_y = m->y;
        return;
    }
    if ((mi->flags & MF_STEAL) && g->gold > 0 && rnd(g, 100) < 35) {
        int take = clampi(g->gold / 3 + roll(g, 2, 6), 1, g->gold);
        g->gold -= take;
        msg(g, "The %s snatches %d gold and flies off!", mi->name, take);
        event(g, EV_STEAL, m->x, m->y, take, m->kind);
        m->used = false;
        return;
    }
    int dmg = roll(g, mi->dmg_n, mi->dmg_d);
    static const char *const verb[] = { "bites", "claws", "hits", "burns", "chills" };
    const char *v = (mi->flags & MF_FIRE) ? verb[3] : (mi->flags & MF_COLD) ? verb[4]
                  : m->kind <= M_RAT ? verb[0] : m->kind <= M_RAVEN ? verb[1] : verb[2];
    msg(g, "The %s %s you.", mi->name, v);
    char cause[48];
    snprintf(cause, sizeof cause, "killed by a %s", mi->name);
    hurt_player(g, dmg, cause, m->x, m->y);
    if ((mi->flags & MF_DRAIN) && g->str > 3 && rnd(g, 100) < 25) {
        g->str--;
        msg(g, "You feel weaker.");
    }
}

/* ---- 魔物の番 ---- */

static int16_t flow[MAP_H][MAP_W];

/* 主人公からの歩く距離（魔物が回り込んで近づくのに使う） */
static void compute_flow(const game_t *g)
{
    static int qx[MAP_W * MAP_H], qy[MAP_W * MAP_H];
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            flow[y][x] = INT16_MAX;
    int head = 0, tail = 0;
    flow[g->py][g->px] = 0;
    qx[tail] = g->px;
    qy[tail++] = g->py;
    while (head < tail) {
        int x = qx[head], y = qy[head++];
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dy)
                    continue;
                int nx = x + dx, ny = y + dy;
                if (!in_map(nx, ny) || flow[ny][nx] != INT16_MAX)
                    continue;
                /* 溶岩も通れるとして数える（通れない魔物は、その手を選ばない） */
                if (!game_can_step(g, x, y, dx, dy, true))
                    continue;
                flow[ny][nx] = (int16_t)(flow[y][x] + 1);
                qx[tail] = nx;
                qy[tail++] = ny;
            }
    }
}

static bool monster_step(game_t *g, monster_t *m, int dx, int dy)
{
    bool fire = (MON[m->kind].flags & MF_FIRE) != 0;
    int nx = m->x + dx, ny = m->y + dy;
    if (!game_can_step(g, m->x, m->y, dx, dy, fire))
        return false;
    if ((nx == g->px && ny == g->py) || game_monster_at(g, nx, ny) >= 0)
        return false;
    m->x = nx;
    m->y = ny;
    return true;
}

static void monster_act(game_t *g, int i)
{
    monster_t *m = &g->mon[i];
    const mon_info_t *mi = &MON[m->kind];
    int d = cheb(m->x, m->y, g->px, g->py);

    if (!m->awake) {
        if ((g->flags[m->y][m->x] & CF_VISIBLE) && d <= 8 && rnd(g, 3) == 0)
            m->awake = true;
        else
            return;
    }
    if (m->fleeing > 0)
        m->fleeing--;

    if (d == 1 && !m->fleeing && (mi->flags & MF_ERRATIC ? rnd(g, 3) != 0 : true)) {
        int dx = g->px - m->x, dy = g->py - m->y;
        /* 斜めに戸口ごしには攻められない（歩けないのと同じ） */
        if (!(dx && dy && (g->tile[m->y][m->x] == T_DOOR || g->tile[g->py][g->px] == T_DOOR))) {
            monster_attack(g, i);
            return;
        }
    }
    if ((mi->flags & MF_ERRATIC) && rnd(g, 2) == 0) {
        monster_step(g, m, range(g, -1, 1), range(g, -1, 1));
        return;
    }
    if (flow[m->y][m->x] > 30 && !m->fleeing)
        return;     /* 遠すぎる：じっとしている */
    /* 距離の地図をたどる（逃げるときは逆） */
    int best = flow[m->y][m->x], bdx = 0, bdy = 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int nx = m->x + dx, ny = m->y + dy;
            if ((!dx && !dy) || !in_map(nx, ny) || flow[ny][nx] == INT16_MAX)
                continue;
            if (!game_can_step(g, m->x, m->y, dx, dy, (mi->flags & MF_FIRE) != 0))
                continue;
            if (game_monster_at(g, nx, ny) >= 0 || (nx == g->px && ny == g->py))
                continue;
            int v = flow[ny][nx];
            if (m->fleeing ? v > best : v < best) {
                best = v;
                bdx = dx;
                bdy = dy;
            }
        }
    if (bdx || bdy)
        monster_step(g, m, bdx, bdy);
}

static void maybe_wander_in(game_t *g)
{
    if (rnd(g, 140) != 0)
        return;
    int n = 0;
    for (int i = 0; i < MAX_MON; i++)
        n += g->mon[i].used;
    if (n >= MAX_MON - 4)
        return;
    for (int tries = 0; tries < 20; tries++) {
        int x, y;
        if (!free_floor_in(g, &g->room[rnd(g, g->room_count)], &x, &y))
            continue;
        if (g->flags[y][x] & CF_VISIBLE)
            continue;
        spawn_monster(g, random_monster(g), x, y, true);
        return;
    }
}

/* 主人公が 1 ターン使ったあと */
static void end_turn(game_t *g)
{
    if (g->phase != G_PLAYING)
        return;
    g->turn++;

    /* 空腹 */
    int before = g->food;
    if (g->food > 0)
        g->food--;
    if (before >= 300 && g->food < 300)
        msg(g, "You are getting hungry.");
    else if (before >= 100 && g->food < 100)
        msg(g, "You feel weak with hunger.");
    if (g->food <= 0 && g->turn % 3 == 0) {
        if (g->turn % 15 == 0)
            msg(g, "You are starving!");
        hurt_player(g, 1, "starved", g->px, g->py);
    }

    /* 傷が治る */
    int every = 20 - g->level * 2;
    if (every < 3)
        every = 3;
    if (g->food > 0 && g->hp < g->max_hp && ++g->regen_count >= every) {
        g->regen_count = 0;
        g->hp++;
    }
    if (g->confused > 0 && --g->confused == 0)
        msg(g, "You feel less confused.");
    if (g->seeing > 0 && --g->seeing == 0)
        msg(g, "Your sight returns to normal.");

    /* 魔物 */
    compute_flow(g);
    for (int i = 0; i < MAX_MON && g->phase == G_PLAYING; i++) {
        monster_t *m = &g->mon[i];
        if (!m->used)
            continue;
        if ((MON[m->kind].flags & MF_REGEN) && m->hp < m->max_hp && g->turn % 2 == 0)
            m->hp++;
        m->energy += MON[m->kind].speed;
        while (m->used && m->energy >= 12 && g->phase == G_PLAYING) {
            m->energy -= 12;
            monster_act(g, i);
        }
    }
    maybe_wander_in(g);
    update_vision(g);
}

/* ---- 行動 ---- */

static void search_around(game_t *g, int chance)
{
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int x = g->px + dx, y = g->py + dy;
            if (in_map(x, y) && g->tile[y][x] == T_SECRET && rnd(g, 100) < chance) {
                g->tile[y][x] = T_DOOR;
                g->flags[y][x] |= CF_SEEN;
                msg(g, "You find a hidden door!");
                event(g, EV_FOUND, x, y, 0, 0);
            }
        }
}

bool game_move(game_t *g, int dx, int dy)
{
    if (g->phase != G_PLAYING || (!dx && !dy))
        return false;
    if (g->confused > 0 && rnd(g, 2) == 0) {
        dx = range(g, -1, 1);
        dy = range(g, -1, 1);
        if (!dx && !dy)
            dx = 1;
    }
    int nx = g->px + dx, ny = g->py + dy;
    int mi = game_monster_at(g, nx, ny);
    if (mi >= 0) {
        if (dx && dy && (g->tile[g->py][g->px] == T_DOOR || g->tile[ny][nx] == T_DOOR))
            return false;
        attack(g, mi);
        end_turn(g);
        return true;
    }
    if (!game_can_step(g, g->px, g->py, dx, dy, false)) {
        if (in_map(nx, ny) && g->tile[ny][nx] == T_LAVA)
            msg(g, "The lava would burn you to ash.");
        return false;
    }
    g->px = nx;
    g->py = ny;
    pick_up(g);
    if (g->tile[ny][nx] == T_DOWN)
        msg(g, "There is a staircase down here.  Press > or Enter.");
    else if (g->tile[ny][nx] == T_UP)
        msg(g, "There is a staircase up here.  Press < or Enter.");
    search_around(g, 8);
    end_turn(g);
    return true;
}

static int visible_monsters(const game_t *g)
{
    int n = 0;
    for (int i = 0; i < MAX_MON; i++)
        if (g->mon[i].used && (g->flags[g->mon[i].y][g->mon[i].x] & CF_VISIBLE))
            n++;
    return n;
}

int game_run(game_t *g, int dx, int dy)
{
    int steps = 0;
    int serial = g->msg_serial, hp = g->hp;
    while (steps < 60 && g->phase == G_PLAYING) {
        if (steps > 0 && visible_monsters(g) > 0)
            break;
        if (!game_move(g, dx, dy))
            break;
        steps++;
        if (g->msg_serial != serial || g->hp < hp || g->ev_count > 0)
            break;
        int t = g->tile[g->py][g->px];
        if (t == T_DOOR || t == T_DOWN || t == T_UP || game_item_at(g, g->px, g->py) >= 0)
            break;
        /* 次のマスに何かあれば止まる */
        int nx = g->px + dx, ny = g->py + dy;
        if (game_item_at(g, nx, ny) >= 0 || game_monster_at(g, nx, ny) >= 0)
            break;
    }
    return steps;
}

bool game_rest(game_t *g)
{
    if (g->phase != G_PLAYING)
        return false;
    search_around(g, 4);
    end_turn(g);
    return true;
}

bool game_search(game_t *g)
{
    if (g->phase != G_PLAYING)
        return false;
    int serial = g->msg_serial;
    search_around(g, 30 + g->level * 3);
    if (serial == g->msg_serial)
        msg(g, "You search the walls around you.");
    end_turn(g);
    return true;
}

bool game_stairs(game_t *g)
{
    if (g->phase != G_PLAYING)
        return false;
    int t = g->tile[g->py][g->px];
    if (t == T_DOWN) {
        g->depth++;
        if (g->depth > g->max_depth)
            g->max_depth = g->depth;
        new_level(g, false);
        msg(g, g->depth == MAX_DEPTH ? "Depth %d.  The air shimmers with heat." : "You descend to depth %d.", g->depth);
        event(g, EV_STAIRS, g->px, g->py, g->depth, 1);
        return true;
    }
    if (t == T_UP) {
        if (!g->has_stone) {
            msg(g, "You cannot return without the Ember Stone.");
            return false;
        }
        if (g->depth == 1) {
            g->phase = G_WON;
            msg(g, "You climb out into the cold daylight with the Ember Stone!");
            event(g, EV_WIN, g->px, g->py, 0, 0);
            return true;
        }
        g->depth--;
        new_level(g, true);
        msg(g, "You climb up to depth %d.", g->depth);
        event(g, EV_STAIRS, g->px, g->py, g->depth, 0);
        return true;
    }
    msg(g, "There are no stairs here.");
    return false;
}

static bool check_item(game_t *g, int idx, item_class_t cls, const char *what)
{
    if (idx < 0 || idx >= g->inv_count) {
        msg(g, "You have no such item.");
        return false;
    }
    if (g->inv[idx].cls != cls) {
        msg(g, "That is not %s.", what);
        return false;
    }
    return true;
}

bool game_quaff(game_t *g, int idx)
{
    if (g->phase != G_PLAYING || !check_item(g, idx, IC_POTION, "a potion"))
        return false;
    int k = g->inv[idx].kind;
    bool was_known = g->known_potion[k];
    g->known_potion[k] = true;
    event(g, EV_USE, g->px, g->py, 0, IC_POTION);
    switch (k) {
    case P_HEAL: {
        int h = roll(g, 3, 6) + g->level * 2;
        if (g->hp + h > g->max_hp && g->hp == g->max_hp)
            g->max_hp++;
        g->hp = clampi(g->hp + h, 0, g->max_hp);
        g->confused = 0;
        msg(g, "You feel better.");
        event(g, EV_HEAL, g->px, g->py, h, 0);
        break;
    }
    case P_GREATER_HEAL:
        if (g->hp == g->max_hp)
            g->max_hp += 3;
        event(g, EV_HEAL, g->px, g->py, g->max_hp - g->hp, 0);
        g->hp = g->max_hp;
        g->confused = 0;
        msg(g, "You feel much better.");
        break;
    case P_STRENGTH:
        if (g->str < g->max_str)
            g->str = g->max_str;
        else
            g->str = ++g->max_str;
        msg(g, "You feel stronger.  What bulging muscles!");
        event(g, EV_HEAL, g->px, g->py, 0, 1);
        break;
    case P_SICKNESS: {
        int d = roll(g, 1, 6);
        if (d >= g->hp)
            d = g->hp - 1;
        g->hp -= d;
        msg(g, "Yuck!  That tasted foul.");
        if (d > 0)
            event(g, EV_HURT, g->px, g->py, d, 0);
        break;
    }
    case P_CONFUSION:
        g->confused += range(g, 8, 16);
        msg(g, "The cave starts to spin around you.");
        break;
    case P_SEEING:
        g->seeing += 80;
        msg(g, "You sense the creatures of this level.");
        break;
    }
    if (!was_known) {
        char name[64];
        item_t it = { IC_POTION, k, 1, 0 };
        msg(g, "(That was a %s.)", game_item_name(g, &it, name, sizeof name));
    }
    inv_use_one(g, idx);
    end_turn(g);
    return true;
}

static void teleport(game_t *g)
{
    int here = room_of(g, g->px, g->py);
    for (int tries = 0; tries < 40; tries++) {
        int r = rnd(g, g->room_count);
        int x, y;
        if (r == here && g->room_count > 1)
            continue;
        if (free_floor_in(g, &g->room[r], &x, &y)) {
            g->px = x;
            g->py = y;
            event(g, EV_TELEPORT, x, y, 0, 0);
            return;
        }
    }
}

bool game_read(game_t *g, int idx)
{
    if (g->phase != G_PLAYING || !check_item(g, idx, IC_SCROLL, "a scroll"))
        return false;
    int k = g->inv[idx].kind;
    bool was_known = g->known_scroll[k];
    g->known_scroll[k] = true;
    event(g, EV_USE, g->px, g->py, 0, IC_SCROLL);
    switch (k) {
    case S_MAP:
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++)
                if (g->tile[y][x] != T_ROCK)
                    g->flags[y][x] |= CF_SEEN;
        msg(g, "A map of this level forms in your mind.");
        break;
    case S_TELEPORT:
        teleport(g);
        msg(g, "The world twists around you.");
        break;
    case S_ENCH_WEAPON:
        if (g->wielded >= 0) {
            g->inv[g->wielded].ench++;
            msg(g, "Your weapon glows red for a moment.");
            event(g, EV_HEAL, g->px, g->py, 0, 2);
        } else {
            msg(g, "Your hands tingle.");
        }
        break;
    case S_ENCH_ARMOR:
        if (g->worn >= 0) {
            g->inv[g->worn].ench++;
            msg(g, "Your armor glows silver for a moment.");
            event(g, EV_HEAL, g->px, g->py, 0, 3);
        } else {
            msg(g, "Your skin tingles.");
        }
        break;
    case S_SLEEP: {
        int n = 0;
        for (int i = 0; i < MAX_MON; i++)
            if (g->mon[i].used && (g->flags[g->mon[i].y][g->mon[i].x] & CF_VISIBLE)) {
                g->mon[i].awake = false;
                n++;
            }
        msg(g, n ? "A soft hum fills the cave.  The creatures fall asleep." : "A soft hum fills the cave.");
        break;
    }
    case S_FEAR: {
        int n = 0;
        for (int i = 0; i < MAX_MON; i++)
            if (g->mon[i].used && (g->flags[g->mon[i].y][g->mon[i].x] & CF_VISIBLE)) {
                g->mon[i].fleeing = 20;
                g->mon[i].awake = true;
                n++;
            }
        msg(g, n ? "You hear a terrible roar.  The creatures turn and flee!" : "You hear a terrible roar.");
        break;
    }
    }
    if (!was_known) {
        char name[64];
        item_t it = { IC_SCROLL, k, 1, 0 };
        msg(g, "(That was a %s.)", game_item_name(g, &it, name, sizeof name));
    }
    inv_use_one(g, idx);
    end_turn(g);
    return true;
}

bool game_eat(game_t *g, int idx)
{
    if (g->phase != G_PLAYING || !check_item(g, idx, IC_FOOD, "something to eat"))
        return false;
    int k = g->inv[idx].kind;
    event(g, EV_USE, g->px, g->py, 0, IC_FOOD);
    g->food = clampi(g->food + (k == 0 ? 1100 : 900), 0, 2000);
    msg(g, k == 0 ? "That dried fish was chewy but filling." : "The rye bread is dense and sweet.");
    inv_use_one(g, idx);
    end_turn(g);
    return true;
}

bool game_equip(game_t *g, int idx)
{
    if (g->phase != G_PLAYING)
        return false;
    if (idx < 0 || idx >= g->inv_count) {
        msg(g, "You have no such item.");
        return false;
    }
    char name[64];
    const item_t *it = &g->inv[idx];
    if (it->cls == IC_WEAPON) {
        if (g->wielded == idx) {
            msg(g, "You are already holding that.");
            return false;
        }
        g->wielded = idx;
        msg(g, "You now wield the %s.", game_item_name(g, it, name, sizeof name));
    } else if (it->cls == IC_ARMOR) {
        if (g->worn == idx) {
            msg(g, "You are already wearing that.");
            return false;
        }
        g->worn = idx;
        msg(g, "You now wear the %s.", game_item_name(g, it, name, sizeof name));
    } else {
        msg(g, "You cannot wield or wear that.");
        return false;
    }
    event(g, EV_USE, g->px, g->py, 0, it->cls);
    end_turn(g);
    return true;
}

bool game_drop(game_t *g, int idx)
{
    if (g->phase != G_PLAYING)
        return false;
    if (idx < 0 || idx >= g->inv_count) {
        msg(g, "You have no such item.");
        return false;
    }
    if (game_item_at(g, g->px, g->py) >= 0 || g->tile[g->py][g->px] != T_FLOOR) {
        msg(g, "There is no room to drop anything here.");
        return false;
    }
    if (g->inv[idx].cls == IC_STONE) {
        msg(g, "You came all this way for it.  You keep the stone.");
        return false;
    }
    item_t it = g->inv[idx];
    it.count = 1;
    char name[64];
    msg(g, "You drop the %s.", game_item_name(g, &it, name, sizeof name));
    place_item(g, g->px, g->py, it);
    event(g, EV_DROP, g->px, g->py, 0, it.cls);
    inv_use_one(g, idx);
    end_turn(g);
    return true;
}

/* ---- 行けるところ ---- */

/* 主人公の場所から行けるマスに印を付ける（隠し戸は、探せば通れるとして数える） */
static void reach(const game_t *g, uint8_t seen[MAP_H][MAP_W])
{
    static int qx[MAP_W * MAP_H], qy[MAP_W * MAP_H];
    memset(seen, 0, sizeof(uint8_t) * MAP_H * MAP_W);
    int head = 0, tail = 0;
    seen[g->py][g->px] = 1;
    qx[tail] = g->px;
    qy[tail++] = g->py;
    while (head < tail) {
        int x = qx[head], y = qy[head++];
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int nx = x + dx, ny = y + dy;
                if ((!dx && !dy) || !in_map(nx, ny) || seen[ny][nx])
                    continue;
                bool secret = g->tile[ny][nx] == T_SECRET, from_secret = g->tile[y][x] == T_SECRET;
                if (secret || from_secret) {
                    if (dx && dy)
                        continue;
                    if (!secret && !game_passable(g, nx, ny, false))
                        continue;
                } else if (!game_can_step(g, x, y, dx, dy, false)) {
                    continue;
                }
                seen[ny][nx] = 1;
                qx[tail] = nx;
                qy[tail++] = ny;
            }
    }
}

static bool walk_tile(int t)
{
    return t == T_FLOOR || t == T_DOWN || t == T_UP || t == T_WATER || t == T_CORRIDOR;
}

/* 溶岩に囲まれて行けなくなった床を、溶岩にする（品物や階段が置かれないように） */
static void fill_unreachable(game_t *g)
{
    static uint8_t seen[MAP_H][MAP_W];
    reach(g, seen);
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            if (walk_tile(g->tile[y][x]) && !seen[y][x])
                g->tile[y][x] = T_LAVA;
}

/* 探さなくても（隠し戸を壁として）、主人公から階段と石へ行けるか */
bool game_goals_open(const game_t *g)
{
    static uint8_t seen[MAP_H][MAP_W];
    static int qx[MAP_W * MAP_H], qy[MAP_W * MAP_H];
    memset(seen, 0, sizeof seen);
    int head = 0, tail = 0;
    seen[g->py][g->px] = 1;
    qx[tail] = g->px;
    qy[tail++] = g->py;
    while (head < tail) {
        int x = qx[head], y = qy[head++];
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int nx = x + dx, ny = y + dy;
                if ((!dx && !dy) || !in_map(nx, ny) || seen[ny][nx] || !game_can_step(g, x, y, dx, dy, false))
                    continue;
                seen[ny][nx] = 1;
                qx[tail] = nx;
                qy[tail++] = ny;
            }
    }
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            if ((g->tile[y][x] == T_DOWN || g->tile[y][x] == T_UP) && !seen[y][x])
                return false;
    for (int i = 0; i < MAX_FLOOR_ITEMS; i++)
        if (g->fitem[i].used && g->fitem[i].it.cls == IC_STONE && !seen[g->fitem[i].y][g->fitem[i].x])
            return false;
    return true;
}

/* 隠し戸（2 階から）。
 * - BLOCK_PERCENT の階では、階段（10 階では石）への道の戸を 1 つ隠す（探さないと進めない）。
 *   手がかりは地図の形だけ（行き止まりの通路の先か、出口の見えない部屋になる）。
 * - ほかの隠し戸は、脇の部屋や近道だけ。1 つずつ試して、階段への道を切る戸は元に戻す
 *   （階は部屋を木でつないでいて輪がないので、道の途中の戸を隠すとその先が切れる）。 */
#define BLOCK_PERCENT 30

static void hide_doors(game_t *g)
{
    if (g->depth < 2)
        return;
    static int cx[MAP_W * MAP_H / 4], cy[MAP_W * MAP_H / 4];
    int bx = -1, by = -1;
    if (rnd(g, 100) < BLOCK_PERCENT) {
        /* 隠すと階段に行けなくなる戸（＝道の途中の戸）から 1 つ選ぶ */
        int n = 0;
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++) {
                if (g->tile[y][x] != T_DOOR || n >= (int)(sizeof cx / sizeof cx[0]))
                    continue;
                g->tile[y][x] = T_SECRET;
                if (!game_goals_open(g)) {
                    cx[n] = x;
                    cy[n++] = y;
                }
                g->tile[y][x] = T_DOOR;
            }
        if (n > 0) {
            int i = rnd(g, n);
            bx = cx[i];
            by = cy[i];
        }
    }
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            if (g->tile[y][x] != T_DOOR || (x == bx && y == by) || rnd(g, 100) >= 8 + g->depth * 2)
                continue;
            g->tile[y][x] = T_SECRET;
            if (!game_goals_open(g))
                g->tile[y][x] = T_DOOR;
        }
    if (bx >= 0)
        g->tile[by][bx] = T_SECRET;
}

bool game_level_connected(const game_t *g)
{
    static uint8_t seen[MAP_H][MAP_W];
    reach(g, seen);
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            if (walk_tile(g->tile[y][x]) && !seen[y][x])
                return false;
    return true;
}
