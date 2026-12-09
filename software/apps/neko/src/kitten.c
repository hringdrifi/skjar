#include "kitten.h"

#include <string.h>

#include "room.h"

#define RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

/* ---- スプライト ----
 * K：輪郭、O：毛、S：縞、W：白、P：ピンク、E：目、H：目の光、R：口の中、.：透明 */

typedef struct {
    const char *const *rows;
    int count;
} sprite_t;

#define SPRITE(name) { name, (int)(sizeof name / sizeof name[0]) }

static const char *const SIT[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOHEOOOHEOK",
    "KOEEOPOEEOK",
    "KPOWKWKWOPK",
    ".KOOWWWOOK.",
    "..KOOWOOK..",
    ".KOOWWWOOK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKWWOKOOK",
    "KKKKKKKKKKKKK.",
};

/* まばたき */
static const char *const SIT_BLINK[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOOOOOOOOOK",
    "KOKKOPOKKOK",
    "KPOWKWKWOPK",
    ".KOOWWWOOK.",
    "..KOOWOOK..",
    ".KOOWWWOOK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKWWOKOOK",
    "KKKKKKKKKKKKK.",
};

/* しっぽを振る（座っているときの 2 コマ目） */
static const char *const SIT_TAIL[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOHEOOOHEOK",
    "KOEEOPOEEOK",
    "KPOWKWKWOPK",
    ".KOOWWWOOK.",
    "..KOOWOOK..",
    ".KOOWWWOOK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK...",
    "KOOOOWOOOOKKKK",
    "KOWWKOKWWOKOOOK",
    "KKKKKKKKKKKKKK.",
};

/* 鳴く：目を細めて口を開ける */
static const char *const MEOW[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOOKOOOKOOK",
    "KOKOKPKOKOK",
    "KPOKRRRKOPK",
    ".KOOKKKOOK.",
    "..KOOWOOK..",
    ".KOOWWWOOK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKWWOKOOK",
    "KKKKKKKKKKKKK.",
};

/* 鳴く：目を開けたまま */
static const char *const MEOW_OPEN[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOHEOOOHEOK",
    "KOEEOPOEEOK",
    "KPOKRRRKOPK",
    ".KOOKKKOOK.",
    "..KOOWOOK..",
    ".KOOWWWOOK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKWWOKOOK",
    "KKKKKKKKKKKKK.",
};

/* 鳴く：ウインク */
static const char *const WINK[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOHEOOOKOOK",
    "KOEEOPKOKOK",
    "KPOKRRRKOPK",
    ".KOOKKKOOK.",
    "..KOOWOOK..",
    ".KOOWWWOOK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKWWOKOOK",
    "KKKKKKKKKKKKK.",
};

/* 前足を上げる（にこにこ） */
static const char *const PAW[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOOKOOOKOOK",
    "KOKOKPKOKOK",
    "KPOWKWKWOPK.KK",
    ".KOOWWWOOK.KWWK",
    "..KOOWOOKKKKWWK",
    ".KOOWWWOOOOOKK.",
    ".KOOWWWOOKKK...",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK...",
    "KOOOOWOOOOK...",
    "KOWWKOKOOOK...",
    "KKKKKKKKKKK...",
};

/* 毛づくろい（前足をなめる）2 コマ */
static const char *const GROOM_A[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOOOOOOOOOK",
    "KOKKOPOKKOK",
    "KPOWKWKKKKK",
    ".KOOWPKWWWK",
    "..KOOWKWWWK",
    ".KOOWWWKKK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKOOOKOOK",
    "KKKKKKKKKKKKK.",
};

static const char *const GROOM_B[] = {
    ".K.......K.",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOOOOOOOOOK",
    "KOKKOPOKKOK",
    "KPOWKWKWOPK",
    ".KOOWPKKKK.",
    "..KOOKWWWK.",
    ".KOOWWKWWWK",
    ".KOOWWWKKK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKOOOKOOK",
    "KKKKKKKKKKKKK.",
};

/* 威嚇：毛を逆立て、牙をむく */
static const char *const HISS[] = {
    "K.K.......K.K",
    "KOKK.....KKOK",
    ".KOOKKKKKOOK.",
    "KOOOSOSOSOOOK",
    ".KOKKOOOKKOK.",
    "KOOEEKOKEEOOK",
    ".KOOOWPWOOOK.",
    "KOOKKKKKKKOOK",
    ".KOKWRRRWKOK.",
    "KOOKRRPRRKOOK",
    ".KOOKKKKKOOK.",
    "KOOOOWWWOOOOK",
    ".KOOOWWWOOOK.",
    "KOOOOOWOOOOOK",
    ".KOWWKOKWWOK.",
    ".KKKKKKKKKKK.",
};

/* 振り向く：耳を立て、目を丸くしてこちらを見る */
static const char *const LOOK[] = {
    "K.........K",
    "KK.......KK",
    "KOK.....KOK",
    "KOPKKKKKPOK",
    "KOOSOSOSOOK",
    "KOHEOOOHEOK",
    "KOEEOPOEEOK",
    "KPOWWKWWOPK",
    ".KOOWWWOOK.",
    "..KOOWOOK..",
    ".KOOWWWOOK.",
    ".KOOWWWOOK.",
    "KOOOWWWOOOK",
    "KOOOWWWOOOK.KK",
    "KOOOOWOOOOKKOK",
    "KOWWKOKWWOKOOK",
    "KKKKKKKKKKKKK.",
};

/* 驚く：毛がふくらみ、目を見開いて、足を広げて跳び上がる */
static const char *const STARTLE[] = {
    "K.K.......K.K",
    "KOKK.....KKOK",
    ".KOOKKKKKOOK.",
    "KOOOSOSOSOOOK",
    ".KOHEOOOHEOK.",
    "KOOEEOPOEEOOK",
    ".KOOOWKWOOOK.",
    "KOOOOKRKOOOOK",
    ".KOOOWKWOOOK.",
    "KOOOOWWWOOOOK",
    ".KOOOWWWOOOK.",
    "KOOOOWWWOOOOK",
    ".KOOOOWOOOOK.",
    "KOKKKKKKKKKOK",
    "KWK.......KWK",
    "KK.........KK",
};

/* 歩く（右向き）2 コマ。左向きは左右を返して描く */
static const char *const WALK_A[] = {
    "..............K...K..",
    ".............KOK.KOK.",
    ".KK..........KOOKOOK.",
    "KOOK........KOOOOOOOK",
    "KOK.........KOOOOEOOK",
    "KOK..KKKKKKKKOOOOEOPK",
    "KOOKKOOSOSOSOOOOOWWWK",
    ".KOOOOOOOOOOOOOOOWWK.",
    "..KOOOOOOOOOOOOOKKK..",
    "..KOOOOOOOOOOOOOK....",
    "..KOOKKOOKKKOOKOOK...",
    "..KOK.KOK..KOK.KOK...",
    "..KWK.KWK..KWK.KWK...",
    "..KKK.KKK..KKK.KKK...",
};

static const char *const WALK_B[] = {
    "..............K...K..",
    ".KK..........KOK.KOK.",
    "KOOK.........KOOKOOK.",
    "KOK.........KOOOOOOOK",
    "KOK.........KOOOOEOOK",
    "KOOK.KKKKKKKKOOOOEOPK",
    ".KOKKOOSOSOSOOOOOWWWK",
    ".KOOOOOOOOOOOOOOOWWK.",
    "..KOOOOOOOOOOOOOKKK..",
    "..KOOOOOOOOOOOOOK....",
    "..KOOOKKOOKKOOOKK....",
    "...KOKKOK.KOKKOK.....",
    "...KWKKWK.KWKKWK.....",
    "...KKKKKK.KKKKKK.....",
};

/* ごはん（右向きで、頭を下げる）2 コマ */
static const char *const EAT_A[] = {
    ".KK...................",
    "KOOK..................",
    "KOK...KKKKKKKK........",
    "KOOKKKOOSOSOSOKK.K.K..",
    ".KOOOOOOOOOOOOOOKOKOK.",
    "..KOOOOOOOOOOOOOOOOOOK",
    "..KOOOOOOOOOOOOOOOEOOK",
    "..KOOKKOOKKKOOKOOOOOPK",
    "..KOK.KOK..KOK.KOOWWK.",
    "..KWK.KWK..KWK..KKKK..",
    "..KKK.KKK..KKK........",
};

static const char *const EAT_B[] = {
    ".KK...................",
    "KOOK..................",
    "KOK...KKKKKKKK........",
    "KOOKKKOOSOSOSOKK......",
    ".KOOOOOOOOOOOOOOKK.K..",
    "..KOOOOOOOOOOOOOOOKOK.",
    "..KOOOOOOOOOOOOOOOOOOK",
    "..KOOKKOOKKKOOKOOOEOOK",
    "..KOK.KOK..KOK.KOOOOPK",
    "..KWK.KWK..KWK..KOWWK.",
    "..KKK.KKK..KKK...KKK..",
};

/* 寝る（丸くなる）2 コマ：息で背中が上下する */
static const char *const SLEEP_A[] = {
    "......................",
    "...KK.....KK..........",
    "..KOOK...KOOK.........",
    "..KOPOKKKOPOKKKKKK....",
    ".KOOOSOSOSOOOOOOOOKK..",
    ".KOOOOOOOOOOOSOOSOOOK.",
    ".KOKKOOOKKOOOOOOOOOOOK",
    ".KOOOOPOOOOOOOSOOSOOOK",
    ".KOOOWWWOOOOOOOOOOOOOK",
    "..KOOOOOOOKKKKKKOOOOK.",
    "..KKOOOOOKOOOOOOKKKK..",
    "....KKKKKKKKKKKKK.....",
};

static const char *const SLEEP_B[] = {
    "...KK.....KK..........",
    "..KOOK...KOOKKKKKK....",
    "..KOPOKKKOPOOOOOOOKK..",
    ".KOOOSOSOSOOOOOOOOOOK.",
    ".KOOOOOOOOOOOSOOSOOOK.",
    ".KOOOOOOOOOOOOOOOOOOOK",
    ".KOKKOOOKKOOOOOOOOOOOK",
    ".KOOOOPOOOOOOOSOOSOOOK",
    ".KOOOWWWOOOOOOOOOOOOOK",
    "..KOOOOOOOKKKKKKOOOOK.",
    "..KKOOOOOKOOOOOOKKKK..",
    "....KKKKKKKKKKKKK.....",
};

static const sprite_t SP_SIT = SPRITE(SIT), SP_BLINK = SPRITE(SIT_BLINK), SP_TAIL = SPRITE(SIT_TAIL);
static const sprite_t SP_MEOW = SPRITE(MEOW), SP_MEOW_OPEN = SPRITE(MEOW_OPEN), SP_WINK = SPRITE(WINK), SP_PAW = SPRITE(PAW);
static const sprite_t SP_GROOM_A = SPRITE(GROOM_A), SP_GROOM_B = SPRITE(GROOM_B), SP_HISS = SPRITE(HISS);
static const sprite_t SP_WALK_A = SPRITE(WALK_A), SP_WALK_B = SPRITE(WALK_B);
static const sprite_t SP_EAT_A = SPRITE(EAT_A), SP_EAT_B = SPRITE(EAT_B);
static const sprite_t SP_SLEEP_A = SPRITE(SLEEP_A), SP_SLEEP_B = SPRITE(SLEEP_B);
static const sprite_t SP_LOOK = SPRITE(LOOK), SP_STARTLE = SPRITE(STARTLE);

static uint32_t sprite_color(char ch)
{
    switch (ch) {
    case 'K': return RGB(74, 44, 42);
    case 'O': return RGB(242, 166, 90);
    case 'S': return RGB(214, 124, 58);
    case 'W': return RGB(255, 244, 228);
    case 'P': return RGB(240, 150, 160);
    case 'E': return RGB(40, 30, 40);
    case 'H': return RGB(255, 255, 255);
    case 'R': return RGB(200, 60, 70);
    default:  return 0;
    }
}

static int sprite_width(const sprite_t *s)
{
    int w = 0;
    for (int r = 0; r < s->count; r++) {
        int len = (int)strlen(s->rows[r]);
        if (len > w)
            w = len;
    }
    return w;
}

/* 中心の x（cx）と、いちばん下の行の y（bottom）を合わせて描く。flip で左右を返す */
static void draw_sprite(uint32_t *fb, const sprite_t *s, int cx, int bottom, bool flip)
{
    int w = sprite_width(s);
    int x0 = cx - w / 2, y0 = bottom - s->count + 1;
    for (int r = 0; r < s->count; r++) {
        const char *row = s->rows[r];
        for (int c = 0; row[c]; c++) {
            if (row[c] == '.')
                continue;
            room_dot(fb, flip ? x0 + w - 1 - c : x0 + c, y0 + r, sprite_color(row[c]));
        }
    }
}

/* ---- 吹き出しの字（高さ 5 ドット） ---- */

typedef struct {
    char ch;
    const char *rows[5];
} glyph_t;

static const glyph_t GLYPHS[] = {
    { 'N', { "#..#", "##.#", "#.##", "#..#", "#..#" } },
    { 'Y', { "#.#", "#.#", ".#.", ".#.", ".#." } },
    { 'A', { ".#.", "#.#", "###", "#.#", "#.#" } },
    { 'M', { "#...#", "##.##", "#.#.#", "#...#", "#...#" } },
    { 'E', { "###", "#..", "##.", "#..", "###" } },
    { 'W', { "#...#", "#...#", "#.#.#", "##.##", "#...#" } },
    { 'S', { ".##", "#..", ".#.", "..#", "##." } },
    { 'H', { "#.#", "#.#", "###", "#.#", "#.#" } },
    { 'Z', { "###", "..#", ".#.", "#..", "###" } },
    { '!', { "#", "#", "#", ".", "#" } },
    { '?', { "##.", "..#", ".#.", "...", ".#." } },
    { '~', { ".....", ".#...", "#.#.#", "...#.", "....." } },
    { '.', { ".", ".", ".", ".", "#" } },
    { ' ', { "..", "..", "..", "..", ".." } },
};

static const glyph_t *find_glyph(char ch)
{
    for (int i = 0; i < (int)(sizeof GLYPHS / sizeof GLYPHS[0]); i++) {
        if (GLYPHS[i].ch == ch)
            return &GLYPHS[i];
    }
    return NULL;
}

static int text_width(const char *text)
{
    int w = 0;
    for (const char *p = text; *p; p++) {
        const glyph_t *g = find_glyph(*p);
        if (g)
            w += (int)strlen(g->rows[0]) + 1;
    }
    return w > 0 ? w - 1 : 0;
}

/* 吹き出し：しっぽ（左下の角）が (tail_x, tail_y) を指す */
static void draw_bubble(uint32_t *fb, const char *text, int tail_x, int tail_y, uint32_t paper, uint32_t ink)
{
    int w = text_width(text) + 4, h = 9;
    int x = tail_x - 3, y = tail_y - h - 2;
    if (x + w > ROOM_W - 1) x = ROOM_W - 1 - w;
    if (x < 1) x = 1;
    if (y < 1) y = 1;
    room_rect(fb, x + 1, y, x + w - 2, y + h - 1, paper);
    room_rect(fb, x, y + 1, x + w - 1, y + h - 2, paper);
    room_rect(fb, x + 3, y + h, x + 5, y + h, paper);
    room_rect(fb, x + 3, y + h + 1, x + 4, y + h + 1, paper);
    int gx = x + 2;
    for (const char *p = text; *p; p++) {
        const glyph_t *g = find_glyph(*p);
        if (!g)
            continue;
        for (int r = 0; r < 5; r++) {
            for (int c = 0; g->rows[r][c]; c++) {
                if (g->rows[r][c] == '#')
                    room_dot(fb, gx + c, y + 2 + r, ink);
            }
        }
        gx += (int)strlen(g->rows[0]) + 1;
    }
}

/* ---- 動き ---- */

typedef enum {
    ST_SIT,
    ST_WALK,
    ST_GROOM,
    ST_EAT,
    ST_SLEEP,
    ST_REACT,       /* キーに鳴いて答えている */
    ST_HISS,
    ST_LOOK,        /* 呼ばれて、こちらを見ている */
    ST_STARTLE,     /* 大きな音に驚いて跳び上がった */
} state_t;

typedef enum {
    REACT_MEOW,
    REACT_MEOW_OPEN,
    REACT_WINK,
    REACT_PAW,
    REACT_HOP,
    REACT_COUNT
} react_t;

#define WALK_SPEED   16.0f      /* ドット / 秒 */
#define REACT_MS     650
#define HISS_MS      1000
#define FLEE_SPEED   52.0f      /* 驚いて逃げるとき（ドット / 秒） */
#define LOOK_MS      1800
#define STARTLE_MS   700
#define WARY_MS      3000       /* 逃げた先で、まだ用心している */

static struct {
    state_t state;
    uint32_t since;             /* 今の状態になった時刻 */
    uint32_t until;             /* 今の状態を終える時刻（歩くときは使わない） */
    float x;                    /* 中心の x */
    int target;                 /* 歩く先 */
    state_t after_walk;         /* 着いたらすること */
    bool left;                  /* 左を向いている */
    int react;
    const char *words;          /* 吹き出しの言葉 */
    const char *look_words;     /* こちらを見ているときの吹き出し（"?" "!" "..."） */
    bool sleepy;                /* 寝ていたのを起こされた（はじめは目をしょぼしょぼさせる） */
    bool fleeing;               /* 驚いて逃げている（速く歩く） */
    uint32_t reply_at;          /* 鳴いて返事をする時刻（0 ならしない） */
    int look_reply_percent;     /* 歩いて来て見るときに、返事をする確率 */
    uint32_t last_tick;
    uint32_t blink_at;
    uint32_t rng;
} k;

static bool scripted;           /* 紹介の動画用：台本どおりに動かす */

static const char *const WORDS[] = { "NYA", "NYA!", "MEW", "NYAN", "NYA~", "MYA?", "NYAA" };
#define WORD_COUNT ((int)(sizeof WORDS / sizeof WORDS[0]))

static int rnd(int n)
{
    k.rng = k.rng * 1664525u + 1013904223u;
    return (int)((k.rng >> 8) % (uint32_t)n);
}

static void enter(state_t s, uint32_t now, uint32_t duration)
{
    if (scripted && s != ST_REACT && s != ST_HISS)
        duration = 0x7FFFFFFF;      /* 次の kitten_cue まで続ける */
    k.state = s;
    k.since = now;
    k.until = now + duration;
}

static void sit(uint32_t now)
{
    enter(ST_SIT, now, 2500 + (uint32_t)rnd(5000));
    k.blink_at = now + 800 + (uint32_t)rnd(2500);
}

static void walk(int target, state_t after, uint32_t now)
{
    if (target < ROOM_WALK_MIN) target = ROOM_WALK_MIN;
    if (target > ROOM_BOWL_X) target = ROOM_BOWL_X;
    k.target = target;
    k.after_walk = after;
    k.left = target < (int)k.x;
    k.fleeing = false;
    enter(ST_WALK, now, 0);
}

/* 歩いて着いた、または座り終えた：次にすることを決める */
static void arrive(uint32_t now)
{
    switch (k.after_walk) {
    case ST_SLEEP:
        enter(ST_SLEEP, now, 20000 + (uint32_t)rnd(40000));
        break;
    case ST_LOOK:
        k.fleeing = false;
        k.sleepy = false;
        enter(ST_LOOK, now, k.look_words[0] == '.' ? WARY_MS : LOOK_MS);
        if (k.look_reply_percent > 0 && rnd(100) < k.look_reply_percent)
            k.reply_at = now + 500;
        break;
    case ST_EAT:
        k.left = false;
        enter(ST_EAT, now, 5000 + (uint32_t)rnd(4000));
        break;
    default:
        sit(now);
        break;
    }
}

static void choose_next(uint32_t now, bool night)
{
    int r = rnd(100);
    int sleepy = night ? 35 : 12;
    if (r < sleepy)
        walk(ROOM_BED_X, ST_SLEEP, now);
    else if (r < sleepy + 12)
        walk(ROOM_BOWL_X, ST_EAT, now);
    else if (r < sleepy + 30)
        enter(ST_GROOM, now, 3500 + (uint32_t)rnd(3000));
    else if (r < sleepy + 65)
        walk(ROOM_WALK_MIN + rnd(ROOM_WALK_MAX - ROOM_WALK_MIN), ST_SIT, now);
    else
        sit(now);
}

void kitten_init(uint32_t seed, uint32_t now_ms)
{
    memset(&k, 0, sizeof k);
    k.rng = seed ? seed : 1;
    k.x = 158;
    k.last_tick = now_ms;
    k.react = -1;
    k.words = WORDS[0];
    k.look_words = "?";
    sit(now_ms);
}

void kitten_tick(uint32_t now_ms, bool night)
{
    uint32_t dt = now_ms - k.last_tick;
    k.last_tick = now_ms;
    if (dt > 500)
        dt = 500;

    switch (k.state) {
    case ST_WALK: {
        float step = (k.fleeing ? FLEE_SPEED : WALK_SPEED) * (float)dt / 1000.0f;
        float d = (float)k.target - k.x;
        if (d > -step && d < step) {
            k.x = (float)k.target;
            arrive(now_ms);
        } else {
            k.x += d > 0 ? step : -step;
        }
        break;
    }
    case ST_SIT:
        if ((int32_t)(now_ms - k.until) >= 0)
            choose_next(now_ms, night);
        else if ((int32_t)(now_ms - k.blink_at) >= 160)
            k.blink_at = now_ms + 1500 + (uint32_t)rnd(3500);
        break;
    case ST_STARTLE:
        if ((int32_t)(now_ms - k.until) >= 0) {
            /* 部屋の遠い方へ逃げて、用心して見る */
            int far = k.x < (ROOM_WALK_MIN + ROOM_WALK_MAX) / 2 ? ROOM_WALK_MAX : ROOM_WALK_MIN;
            k.look_words = "...";
            k.look_reply_percent = 0;
            walk(far, ST_LOOK, now_ms);
            k.fleeing = true;
        }
        break;
    default:
        if ((int32_t)(now_ms - k.until) >= 0)
            sit(now_ms);
        break;
    }
}

/* こちらを向く。reply_percent の確率で、少しして鳴いて返事をする */
static void look(const char *words, int reply_percent, uint32_t now_ms)
{
    k.sleepy = k.state == ST_SLEEP;
    k.look_words = words;
    k.reply_at = 0;
    k.fleeing = false;
    enter(ST_LOOK, now_ms, k.sleepy ? LOOK_MS + 600 : LOOK_MS);
    if (rnd(100) < reply_percent)
        k.reply_at = now_ms + (k.sleepy ? 1100 : 600);
}

/* 驚いている・用心している・威嚇している・鳴いているときは、呼んでも聞かない */
static bool busy(void)
{
    return k.state == ST_HISS || k.state == ST_STARTLE || k.state == ST_REACT || k.fleeing ||
           (k.state == ST_LOOK && k.look_words[0] == '.');
}

void kitten_hear_call(uint32_t now_ms)
{
    if (busy())
        return;
    /* 見ているところをもう一度呼ばれたら、たいてい返事をする */
    int reply = k.state == ST_LOOK ? 80 : k.state == ST_SLEEP ? 30 : 55;
    look("?", reply, now_ms);
}

void kitten_hear_clap(int count, uint32_t now_ms)
{
    if (busy())
        return;
    if (count >= 2 && k.state != ST_SLEEP) {
        /* 続けて叩くと、部屋の真ん中まで来て見上げる */
        k.look_words = "?";
        k.look_reply_percent = 70;
        k.reply_at = 0;
        k.sleepy = false;
        walk((ROOM_WALK_MIN + ROOM_WALK_MAX) / 2, ST_LOOK, now_ms);
        return;
    }
    look(k.state == ST_SLEEP ? "?" : "!", 0, now_ms);
}

void kitten_startle(uint32_t now_ms)
{
    if (k.state == ST_HISS || k.state == ST_STARTLE || k.fleeing)
        return;
    k.reply_at = 0;
    enter(ST_STARTLE, now_ms, STARTLE_MS);
}

bool kitten_reply_due(uint32_t now_ms)
{
    if (!k.reply_at || (int32_t)(now_ms - k.reply_at) < 0)
        return false;
    k.reply_at = 0;
    return k.state == ST_LOOK;
}

void kitten_meow(uint32_t now_ms)
{
    /* 押すたびに、前と違うしぐさと言葉にする */
    int r;
    do {
        r = rnd(REACT_COUNT);
    } while (r == k.react);
    k.react = r;
    const char *w;
    do {
        w = WORDS[rnd(WORD_COUNT)];
    } while (w == k.words);
    k.words = w;
    k.reply_at = 0;
    k.fleeing = false;
    enter(ST_REACT, now_ms, REACT_MS);
}

void kitten_hiss(uint32_t now_ms)
{
    k.reply_at = 0;
    k.fleeing = false;
    enter(ST_HISS, now_ms, HISS_MS);
}

void kitten_walk_to(int x, uint32_t now_ms)
{
    if (k.state == ST_HISS || k.state == ST_REACT || k.state == ST_STARTLE || k.fleeing)
        return;
    k.reply_at = 0;
    walk(x, ST_SIT, now_ms);
}

bool kitten_hit(int x, int y)
{
    int cx = (int)(k.x + 0.5f);
    return x >= cx - 13 && x <= cx + 13 && y >= ROOM_FLOOR_Y - 22 && y <= ROOM_FLOOR_Y + 6;
}

bool kitten_hissing(void)
{
    return k.state == ST_HISS;
}

void kitten_draw(uint32_t *fb, uint32_t now_ms)
{
    int cx = (int)(k.x + 0.5f);
    uint32_t t = now_ms - k.since;
    const uint32_t paper = RGB(255, 255, 255), ink = RGB(74, 44, 42);

    switch (k.state) {
    case ST_WALK:
        draw_sprite(fb, (t / (k.fleeing ? 70 : 170)) % 2 ? &SP_WALK_B : &SP_WALK_A, cx, ROOM_FLOOR_Y, k.left);
        break;
    case ST_GROOM:
        draw_sprite(fb, (t / 320) % 2 ? &SP_GROOM_B : &SP_GROOM_A, cx, ROOM_FLOOR_Y, false);
        break;
    case ST_EAT:
        draw_sprite(fb, (t / 280) % 2 ? &SP_EAT_B : &SP_EAT_A, cx, ROOM_FLOOR_Y, false);
        break;
    case ST_SLEEP: {
        draw_sprite(fb, (t / 1100) % 2 ? &SP_SLEEP_B : &SP_SLEEP_A, cx, ROOM_BED_Y, false);
        static const char *const zzz[] = { "Z", "ZZ", "ZZZ", "ZZ" };
        draw_bubble(fb, zzz[(t / 800) % 4], cx + 12, ROOM_BED_Y - 13, RGB(230, 236, 250), RGB(90, 110, 170));
        break;
    }
    case ST_REACT: {
        const sprite_t *s = k.react == REACT_MEOW_OPEN ? &SP_MEOW_OPEN
                          : k.react == REACT_WINK      ? &SP_WINK
                          : k.react == REACT_PAW       ? &SP_PAW
                          : &SP_MEOW;
        /* ぴょんと跳ねる */
        int hop = 0;
        if (k.react == REACT_HOP)
            hop = t < 90 ? 2 : t < 220 ? 4 : t < 320 ? 2 : 0;
        draw_sprite(fb, s, cx, ROOM_FLOOR_Y - hop, false);
        draw_bubble(fb, k.words, cx + 7, ROOM_FLOOR_Y - 16 - hop, paper, ink);
        break;
    }
    case ST_LOOK: {
        /* 起こされたときは、はじめ目をしょぼしょぼさせる */
        bool drowsy = k.sleepy && t < 700 && (t / 175) % 2 == 0;
        draw_sprite(fb, drowsy ? &SP_BLINK : &SP_LOOK, cx, ROOM_FLOOR_Y, false);
        if (t >= (k.sleepy ? 500u : 120u))
            draw_bubble(fb, k.look_words, cx + 7, ROOM_FLOOR_Y - 17, paper, ink);
        break;
    }
    case ST_STARTLE: {
        /* 跳び上がって（いちばん高くて 9 ドット）、降りたあとは震える */
        int hop = 0, shake = 0;
        if (t < 420) {
            float u = (float)t / 420.0f;
            hop = (int)(36.0f * u * (1.0f - u) + 0.5f);
        } else {
            shake = (t / 45) % 2 ? 1 : -1;
        }
        draw_sprite(fb, &SP_STARTLE, cx + shake, ROOM_FLOOR_Y - hop, false);
        draw_bubble(fb, "!!", cx + 8, ROOM_FLOOR_Y - 17 - hop, RGB(255, 246, 200), RGB(200, 90, 20));
        break;
    }
    case ST_HISS: {
        int shake = t < 450 ? ((t / 50) % 2 ? 1 : -1) : 0;
        draw_sprite(fb, &SP_HISS, cx + shake, ROOM_FLOOR_Y, false);
        draw_bubble(fb, "SHAA!", cx + 8, ROOM_FLOOR_Y - 16, RGB(255, 230, 230), RGB(190, 40, 50));
        break;
    }
    default: {
        const sprite_t *s = &SP_SIT;
        if ((int32_t)(now_ms - k.blink_at) >= 0)
            s = &SP_BLINK;
        else if ((t / 900) % 4 == 3)
            s = &SP_TAIL;
        draw_sprite(fb, s, cx, ROOM_FLOOR_Y, false);
        break;
    }
    }
}

bool kitten_pose(const char *name, uint32_t now_ms)
{
    k.x = 158;
    k.left = false;
    k.words = WORDS[0];
    if (strcmp(name, "sit") == 0) { sit(now_ms); k.blink_at = now_ms + 100000; }
    else if (strcmp(name, "meow") == 0) { k.react = REACT_MEOW; enter(ST_REACT, now_ms, 100000); }
    else if (strcmp(name, "wink") == 0) { k.react = REACT_WINK; k.words = WORDS[3]; enter(ST_REACT, now_ms, 100000); }
    else if (strcmp(name, "paw") == 0) { k.react = REACT_PAW; k.words = WORDS[4]; enter(ST_REACT, now_ms, 100000); }
    else if (strcmp(name, "walk") == 0) { k.x = 120; walk(190, ST_SIT, now_ms); }
    else if (strcmp(name, "groom") == 0) { enter(ST_GROOM, now_ms, 100000); }
    else if (strcmp(name, "eat") == 0) { k.x = ROOM_BOWL_X; enter(ST_EAT, now_ms, 100000); }
    else if (strcmp(name, "sleep") == 0) { k.x = ROOM_BED_X; enter(ST_SLEEP, now_ms, 100000); }
    else if (strcmp(name, "hiss") == 0) { enter(ST_HISS, now_ms - 500, 100000); }
    else if (strcmp(name, "look") == 0) { k.look_words = "?"; enter(ST_LOOK, now_ms - 500, 100000); }
    else if (strcmp(name, "startle") == 0) { enter(ST_STARTLE, now_ms, 100000); }
    else if (strcmp(name, "flee") == 0) { k.x = 120; k.look_words = "..."; walk(40, ST_LOOK, now_ms); k.fleeing = true; }
    else return false;
    return true;
}

void kitten_set_scripted(bool on)
{
    scripted = on;
}

bool kitten_cue(const char *what, int x, uint32_t now_ms)
{
    if (strcmp(what, "sit") == 0) sit(now_ms);
    else if (strcmp(what, "walk") == 0) walk(x, ST_SIT, now_ms);
    else if (strcmp(what, "eat") == 0) walk(ROOM_BOWL_X, ST_EAT, now_ms);
    else if (strcmp(what, "groom") == 0) enter(ST_GROOM, now_ms, 0);
    else if (strcmp(what, "sleep") == 0) walk(ROOM_BED_X, ST_SLEEP, now_ms);
    else return false;
    return true;
}
