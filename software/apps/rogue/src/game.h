/*
 * skjar-rogue の中身（LVGL を使わない。テストから直接呼ぶ）。
 *
 * 氷河の下の溶岩洞を 10 階まで降り、いちばん下にある「残り火の石」（Ember Stone）を持って地上へ戻るゲーム。
 * 1 歩ごとに 1 ターン進む。階はそのつど新しく作る（戻っても同じ階ではない）。
 *
 * 地図：MAP_W × MAP_H のマス。部屋と通路は、地図を 2 つずつに割っていく木（BSP）で作り、
 *   兄弟の部屋の組を、間のすき間を通る通路でつなぐ（どの部屋にも、どこからでも行ける）。
 * 視界：主人公から見通せて（壁でさえぎられず）、明かり（主人公の松明、明るい部屋の火鉢、溶岩、光る魔物）の
 *   届いているマスだけが見える。見たマスは覚えていて、画面では暗く出す。
 */
#ifndef ROGUE_GAME_H
#define ROGUE_GAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAP_W           80
#define MAP_H           28
#define MAX_DEPTH       10      /* 石のある階 */
#define MAX_MON         40
#define MAX_FLOOR_ITEMS 48
#define INV_MAX         12
#define MSG_LINES       6
#define MSG_LEN         120
#define MAX_EVENTS      48
#define MAX_ROOMS       16
#define TORCH_RADIUS    6       /* 主人公の松明 */
#define BRAZIER_RADIUS  9       /* 明るい部屋の火鉢 */
#define SIGHT_RADIUS    14      /* 見通せる遠さ（明かりがあれば） */

typedef enum {
    T_ROCK,         /* 岩（何もない） */
    T_WALL,
    T_FLOOR,
    T_CORRIDOR,
    T_DOOR,         /* 戸口（通れて、見通せる。斜めには出入りできない） */
    T_SECRET,       /* 隠し戸（探すまで壁に見える） */
    T_DOWN,
    T_UP,
    T_WATER,        /* 浅い水（通れる） */
    T_LAVA,         /* 溶岩（通れない。火の魔物だけ通る） */
    T_BRAZIER,      /* 火鉢（通れない、見通せる） */
} tile_t;

/* マスの印 */
enum { CF_SEEN = 1, CF_VISIBLE = 2, CF_LIT_ROOM = 4 };

typedef enum {
    M_BAT, M_RAT, M_FOX, M_RAVEN, M_OOZE, M_DRAUGR, M_WISP, M_WRAITH, M_TROLL, M_WYRM, M_KINDS
} mon_kind_t;

enum {
    MF_FLY = 1,         /* 飛ぶ（今は見た目だけ） */
    MF_ERRATIC = 2,     /* ふらふら動く */
    MF_GLOW = 4,        /* 光る（まわりを照らす） */
    MF_REGEN = 8,       /* 傷が治っていく */
    MF_DRAIN = 16,      /* 当たると力が減る */
    MF_FIRE = 32,       /* 溶岩を通れる */
    MF_COLD = 64,
    MF_STEAL = 128,     /* 当たると金を取って消える */
};

typedef struct {
    const char *name;
    int hp, atk, dmg_n, dmg_d, ac, xp, speed;   /* speed：主人公が 12 */
    int min_depth, max_depth;
    unsigned flags;
} mon_info_t;

typedef struct {
    bool used;
    mon_kind_t kind;
    int x, y;
    int hp, max_hp;
    int energy;
    bool awake;
    int fleeing;        /* 逃げる残りのターン */
    int id;             /* 画面が、動きの補間とひらめきに使う（枠を使い回しても別の魔物とわかる） */
} monster_t;

typedef enum { IC_GOLD, IC_FOOD, IC_POTION, IC_SCROLL, IC_WEAPON, IC_ARMOR, IC_STONE } item_class_t;
enum { P_HEAL, P_GREATER_HEAL, P_STRENGTH, P_SICKNESS, P_CONFUSION, P_SEEING, P_KINDS };
enum { S_MAP, S_TELEPORT, S_ENCH_WEAPON, S_ENCH_ARMOR, S_SLEEP, S_FEAR, S_KINDS };
enum { W_DAGGER, W_AXE, W_SWORD, W_HAMMER, W_KINDS };
enum { A_LEATHER, A_SCALE, A_CHAIN, A_PLATE, A_KINDS };
#define POTION_LOOKS 10

typedef struct {
    item_class_t cls;
    int kind;
    int count;          /* 金なら額、薬・巻物・食べ物なら個数 */
    int ench;           /* 武器と鎧の +n */
} item_t;

typedef struct {
    bool used;
    int x, y;
    item_t it;
} floor_item_t;

/* 画面に知らせること（火花、数字、揺れ）。ターンを進める前に空にする */
typedef enum {
    EV_HIT,         /* 主人公が当てた：(x, y) に value のダメージ */
    EV_MISS,        /* 主人公が外した */
    EV_KILL,        /* (x, y) の魔物 kind を倒した */
    EV_HURT,        /* 主人公が value のダメージを受けた（from は攻めた魔物の場所） */
    EV_DODGE,       /* 魔物が外した */
    EV_HEAL,
    EV_PICKUP,
    EV_LEVEL_UP,
    EV_STAIRS,
    EV_TELEPORT,
    EV_FOUND,       /* 隠し戸を見つけた */
    EV_DIE,
    EV_WIN,
    EV_STEAL,
    EV_USE,         /* 品物を使った（kind は item_class_t。薬を飲む、巻物を読む、食べる、持つ・着る） */
    EV_DROP,
} event_type_t;

typedef struct {
    event_type_t type;
    int x, y;
    int value;
    int kind;
    int from_x, from_y;
} game_event_t;

typedef enum { G_PLAYING, G_DEAD, G_WON } game_phase_t;

typedef struct {
    int x, y, w, h;     /* 壁を含む */
    bool lit;
} room_t;

typedef struct {
    uint32_t rng;
    game_phase_t phase;
    int depth, max_depth;
    int turn;

    uint8_t tile[MAP_H][MAP_W];
    uint8_t flags[MAP_H][MAP_W];
    uint8_t light[MAP_H][MAP_W];    /* 見えるかどうかを決める明るさ（0〜255、ちらつきなし） */
    int room_count;
    room_t room[MAX_ROOMS];

    monster_t mon[MAX_MON];
    int next_mon_id;
    floor_item_t fitem[MAX_FLOOR_ITEMS];

    /* 主人公 */
    int px, py;
    int hp, max_hp, str, max_str, level, xp, gold, food;
    int regen_count;
    item_t inv[INV_MAX];
    int inv_count;
    int wielded, worn;              /* inv の番号。-1 はなし */
    int confused, seeing;           /* 残りのターン */
    bool has_stone;

    /* 名前のわからない薬（色）と巻物（題） */
    bool known_potion[P_KINDS], known_scroll[S_KINDS];
    int potion_look[P_KINDS];
    char scroll_title[S_KINDS][16];

    char msg[MSG_LINES][MSG_LEN];   /* msg[0] がいちばん新しい */
    int msg_serial;                 /* 書き足すたびに増える */
    int msg_turn[MSG_LINES];

    game_event_t ev[MAX_EVENTS];
    int ev_count;

    char death_cause[64];
} game_t;

void game_new(game_t *g, uint32_t seed);
void game_clear_events(game_t *g);

/* 行動（どれも、ターンを使ったら true） */
bool game_move(game_t *g, int dx, int dy);      /* 歩く。魔物がいれば攻める */
int  game_run(game_t *g, int dx, int dy);       /* 何か起きるまで歩き続ける。歩いた数 */
bool game_rest(game_t *g);
bool game_search(game_t *g);
bool game_stairs(game_t *g);                    /* 階段の上で、上るか降りる */
bool game_quaff(game_t *g, int idx);
bool game_read(game_t *g, int idx);
bool game_eat(game_t *g, int idx);
bool game_equip(game_t *g, int idx);            /* 武器を持つ・鎧を着る */
bool game_drop(game_t *g, int idx);

/* 調べる */
const mon_info_t *game_mon_info(mon_kind_t k);
const char *game_item_name(const game_t *g, const item_t *it, char *buf, size_t n);
const char *game_potion_look_name(int look);
uint32_t game_potion_look_rgb(int look);
int game_armor(const game_t *g);
int game_xp_next(const game_t *g);
int game_score(const game_t *g);
int game_monster_at(const game_t *g, int x, int y);   /* mon の番号。-1 はなし */
int game_item_at(const game_t *g, int x, int y);      /* fitem の番号。-1 はなし */
bool game_opaque(const game_t *g, int x, int y);
bool game_passable(const game_t *g, int x, int y, bool fire);
bool game_can_step(const game_t *g, int x, int y, int dx, int dy, bool fire);
const char *game_hunger(const game_t *g);             /* "" か "Hungry" か "Weak" か "Starving" */

/* (cx, cy) から radius マスまで見通せるマスごとに cb を呼ぶ（壁そのものも呼ぶ） */
typedef void (*fov_cb_t)(int x, int y, void *user);
void game_fov(const game_t *g, int cx, int cy, int radius, fov_cb_t cb, void *user);

/* テスト用：主人公の場所から、すべての部屋の床と階段に（隠し戸も通れるとして）行けるか */
bool game_level_connected(const game_t *g);

/* 探さなくても（隠し戸を壁として）、主人公から階段と石へ行けるか */
bool game_goals_open(const game_t *g);

#endif /* ROGUE_GAME_H */
