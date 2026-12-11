/*
 * skjar-rogue のドット絵。説明は sprites.h。
 *
 * 生き物と品物は文字の表（1 文字 = 1 ドット、'.' は透明）から、地形（床、壁、水、溶岩、階段）は
 * 手続き（決まった乱れ）から作る。壁は氷河の下の溶岩洞らしく、玄武岩の柱にする。
 */
#include "sprites.h"

#include <math.h>
#include <string.h>

/* ---- 色 ---- */

#define S(rgb) (((uint32_t)SPR_SOLID << 24) | (rgb))
#define G(rgb) (((uint32_t)SPR_GLOW << 24) | (rgb))

static uint32_t tint_rgb;      /* 'P' 'A' 'a' の色（薬の色、鎧の色） */

static uint32_t scale_rgb(uint32_t rgb, int num, int den)
{
    int r = (int)((rgb >> 16) & 255) * num / den, g = (int)((rgb >> 8) & 255) * num / den, b = (int)(rgb & 255) * num / den;
    r = r > 255 ? 255 : r;
    g = g > 255 ? 255 : g;
    b = b > 255 ? 255 : b;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint32_t pal(char c)
{
    switch (c) {
    case 'k': return S(0x14121A);   /* 輪郭 */
    case 'd': return S(0x3A3840);
    case 'G': return S(0x6E6C78);
    case 'g': return S(0xA8A6B0);
    case 'w': return S(0xEDEBE4);
    case 's': return S(0xE8B48C);   /* 肌 */
    case 'S': return S(0xB07A5C);
    case 'b': return S(0x8A5A32);   /* 革 */
    case 'B': return S(0x5A3820);
    case 'h': return S(0xC08A4A);   /* 小麦色、干し魚 */
    case 'r': return S(0xC0302C);
    case 'R': return S(0x7A1C20);
    case 'o': return S(0xE07A2A);
    case 'y': return S(0xF2C83A);   /* 金 */
    case 'Y': return S(0xFFF0A0);
    case 'c': return S(0xA8DCF0);   /* 氷 */
    case 'C': return S(0x4A8AC8);
    case 'n': return S(0xD8CCA8);   /* 骨 */
    case 'N': return S(0x9A8E70);
    case 'x': return S(0xC8D2DC);   /* 鋼 */
    case 'X': return S(0x6A7888);
    case 't': return S(0x7C8C5C);   /* トロル */
    case 'T': return S(0x4C5A38);
    case 'z': return S(0x6CCB8E);   /* 粘体 */
    case 'Z': return S(0x2E8A64);
    case 'p': return S(0x7A6888);   /* 蝙蝠 */
    case 'v': return S(0x4A3A58);
    case 'K': return S(0x262A3A);   /* 大鴉 */
    case 'l': return S(0x4A5470);
    case 'q': return S(0xD2BC86);   /* 羊皮紙 */
    case 'Q': return S(0x8A7046);
    case 'P': return S(tint_rgb);
    case 'A': return S(scale_rgb(tint_rgb, 5, 4));
    case 'a': return S(scale_rgb(tint_rgb, 3, 5));
    /* 自分で光る */
    case 'F': return G(0xFFF4C0);   /* 炎の芯 */
    case 'O': return G(0xFF9A30);   /* 炎 */
    case 'E': return G(0xFF4030);   /* 赤く光る目 */
    case 'e': return G(0xFFE060);
    case 'I': return G(0xD0F4FF);   /* 氷の光 */
    case 'L': return G(0xFF6A1C);   /* 溶岩 */
    default:  return 0;
    }
}

static void build(sprite_t *s, const char *const rows[SPR])
{
    memset(s, 0, sizeof *s);
    for (int y = 0; y < SPR; y++) {
        const char *r = rows[y];
        int len = r ? (int)strlen(r) : 0;
        for (int x = 0; x < SPR && x < len; x++)
            s->px[y * SPR + x] = pal(r[x]);
    }
}

/* ---- 生き物 ---- */

static const char *const PLAYER[SPR] = {
    "..............O.",
    "............OFO.",
    ".....kkkk...OFO.",
    "....kbbbbk...O..",
    "...kbbBBbbk..B..",
    "...kbsssSbk..B..",
    "...kskssksk..B..",
    "...kBssssBk.kB..",
    "..kXkBBBBkXkks..",
    "..kxXbbhbbXxkk..",
    "..kxkbbhbbkx....",
    "...kskbbbbks....",
    "....kBbbbBk.....",
    "....kBk.kBk.....",
    "....kBk.kBk.....",
    "...kkkk.kkkk....",
};

static const char *const BAT[SPR] = {
    "................",
    "................",
    "................",
    "................",
    ".k............k.",
    ".kk....kk....kk.",
    ".kpk..kvvk..kpk.",
    ".kppkkEvvEkkppk.",
    ".kpppvvvvvvpppk.",
    "..kppvvvvvvppk..",
    "...kkpkvvkpkk...",
    ".....k.kk.k.....",
};

static const char *const RAT[SPR] = {
    "", "", "", "", "", "", "",
    "........kkkk....",
    "......kkGGGGk...",
    ".kk..kGGGGGGGkk.",
    "k..kkGGGgGGGGGrk",
    ".k.kGGGGGgGGGGsk",
    "..kGGGGGGGGGGGk.",
    "...kkGGkkGGkkk..",
    "....kSk..kSk....",
};

static const char *const FOX[SPR] = {
    "", "", "",
    "...........k.k..",
    "..........kgkgk.",
    "..........kwwwk.",
    "..........kwkwwk",
    ".kkk.....kwwwwkk",
    "kwwwk...kwwwwk..",
    "kwgwwkkkwwwwk...",
    ".kwwwwwwwwwwk...",
    "..kkwwwwwwwwk...",
    "...kwwgwwgwwk...",
    "...kwk.kk.kwk...",
    "...kgk.....kgk..",
    "...kk......kk...",
};

static const char *const RAVEN[SPR] = {
    "", "", "", "",
    ".........kkk....",
    "........kKKKk...",
    "........kKgKKk..",
    "........kKKKKyy.",
    "...kkkkkKKKKk...",
    "..kKKKKKKKKKk...",
    ".kKKlKKKKKKKk...",
    "kKKKKlKKKKKk....",
    "...kkKKKKKk.....",
    ".....kyk.yk.....",
    ".....k...k......",
};

static const char *const OOZE[SPR] = {
    "", "", "", "", "",
    "......kkkk......",
    "....kkzzzzkk....",
    "...kzzwwzzzzk...",
    "..kzzwzzzzzzzk..",
    "..kzzzzkzzkzzk..",
    ".kzzzzzzzzzzzzk.",
    ".kzZzzzzzzzzZzk.",
    "kzZZzzzZZzzzZZzk",
    "kZZZZZZZZZZZZZZk",
    ".kkkkkkkkkkkkkk.",
};

static const char *const DRAUGR[SPR] = {
    "....kkkkkk......",
    "...kXGGGGXk.....",
    "..kXGgGGGGXk....",
    "..kknnnnnnkk....",
    "...knIknInk.....",
    "...knnNNnnk.....",
    "....knkknk......",
    "..kkkBBBBkkk..x.",
    ".kBBkBBBBkBBk.x.",
    ".kBnkBBBBkBnk.x.",
    ".kB.kBBBBk.Bkkx.",
    "..k.kBBBBk.knkXk",
    "....kBBBBBk.k.k.",
    "...kBBkBBBk.....",
    "...knk..knk.....",
    "...kk....kk.....",
};

static const char *const WISP[SPR] = {
    "",
    ".......O........",
    "......OO...O....",
    ".....OFO..OO....",
    "....OOFFOOFO....",
    "...OOFFFFFFOO...",
    "...OFFFFFFFFO...",
    "..OOFkFFFFkFOO..",
    "..OFFkFFFFkFFO..",
    "..OFFFFFFFFFFO..",
    "..OOFFFkkFFFOO..",
    "...OOFFFFFFOO...",
    "....OOOFFOOO....",
    "......OOOO......",
};

static const char *const WRAITH[SPR] = {
    "......kkkk......",
    ".....kccccck....",
    "....kcIcccIck...",
    "....kcccCcccck..",
    "...kcccccccccck.",
    "..kcCccccccccCk.",
    ".kcCcccccccccCck",
    ".kCcccccccccccCk",
    "..kCccccccccCk..",
    "..kCcCcccCccCk..",
    "...kCcCcCccCk...",
    "...kC.kCk.kCk...",
    "....k..k...k....",
};

static const char *const TROLL[SPR] = {
    "....kkkkkk......",
    "...kttttttk.....",
    "..kttTttTttk....",
    "..ktkEtkEtTk....",
    "..ktttnTnttk....",
    ".kktttkkktttkk..",
    "ktttTtttttTtttk.",
    "kttkTttttttkttk.",
    "ktk.kTttttTk.ktk",
    "ktk.kttTTttk.ktk",
    "kTk.kttttttk.kTk",
    ".k..kBBBBBBk..k.",
    "....kttkkttk....",
    "....kttk.kttk...",
    "...kTTk...kTTk..",
    "...kkkk...kkkk..",
};

static const char *const WYRM[SPR] = {
    "",
    "........kkkk....",
    ".......kRRRRk...",
    "......kRrrEkRRk.",
    "......kRrrrrRRRk",
    ".......kkRLLLRk.",
    "........kRRRk...",
    ".......kRrRk....",
    "......kRrRk.....",
    "..kkkkRrRk......",
    ".kRRRRrRk..kk...",
    "kRrLLLRRkkRRRk..",
    "kRLLLLLRRRrrRRk.",
    ".kRRRRRRRRRRRk..",
    "..kkkkkkkkkkk...",
};

static const char *const *const MONSTER_ART[M_KINDS] = {
    BAT, RAT, FOX, RAVEN, OOZE, DRAUGR, WISP, WRAITH, TROLL, WYRM,
};

/* ---- 品物 ---- */

static const char *const GOLD[SPR] = {
    "", "", "", "", "", "",
    "..........kkk...",
    ".........kyYyk..",
    ".........kyyyk..",
    "....kkk...kkk...",
    "...kyYyk.kkkk...",
    "..kkyyykkyYyyk..",
    ".kyYykyyyyyyyyk.",
    ".kyyyyyYyyykyyk.",
    "..kkkkkkkkkkkk..",
};

static const char *const FISH[SPR] = {
    "", "", "", "", "", "", "", "",
    ".kk......kkkkk..",
    "khhk...kkhhhhhk.",
    "khhhkkkhhhhhkhhk",
    ".khhhhhhhhhhhhhk",
    "khhhkkkhhhhhhhk.",
    "khhk...kkhhhhk..",
    ".kk......kkkk...",
};

static const char *const BREAD[SPR] = {
    "", "", "", "", "", "", "", "",
    ".....kkkkkk.....",
    "...kkbhhhhbkk...",
    "..kbhhYhhYhhbk..",
    ".kbhhhhhhhhhhbk.",
    ".kbbhhhhhhhhbbk.",
    ".kBbbbbbbbbbbBk.",
    "..kkkkkkkkkkkk..",
};

static const char *const POTION[SPR] = {
    "", "", "", "",
    "......kQQk......",
    "......kggk......",
    "......kggk......",
    ".....kgggGk.....",
    "....kgwPPPGk....",
    "...kgwPPPPPPk...",
    "...kPwPPPPPPk...",
    "...kPPPPPPPak...",
    "...kaPPPPPaak...",
    "....kaaaaaak....",
    ".....kkkkkk.....",
};

static const char *const SCROLL[SPR] = {
    "", "",
    "..kkkkkkkkkkkk..",
    ".kQqqqqqqqqqqQk.",
    ".kQQQQQQQQQQQQk.",
    "..kkqqqqqqqqkk..",
    "...kqBBqBBBqk...",
    "...kqqqqqqqqk...",
    "...kqBBBqBBqk...",
    "...kqqqqqqqqk...",
    "...kqBBqBqqqk...",
    "..kkqqqqqqrrkk..",
    ".kQqqqqqqqrRrQk.",
    ".kQQQQQQQQQrQQk.",
    "..kkkkkkkkkkkk..",
};

static const char *const DAGGER[SPR] = {
    "", "",
    "............kk..",
    "...........kxk..",
    "..........kxXk..",
    ".........kxXk...",
    "........kxXk....",
    ".......kxXk.....",
    "...kk.kxXk......",
    "...kykkxk.......",
    "....kyyk........",
    "....kbkyk.......",
    "...kbk.kk.......",
    "..kBk...........",
    "..kk............",
};

static const char *const AXE[SPR] = {
    "",
    "........kkk.....",
    ".......kxxxk....",
    "......kxxxxxk...",
    "......kxxXkbk...",
    ".......kXkbk....",
    "........kbk.....",
    ".......kbk......",
    "......kbk.......",
    ".....kbk........",
    "....kbk.........",
    "...kBk..........",
    "..kBk...........",
    "..kk............",
};

static const char *const SWORD[SPR] = {
    "..............kk",
    ".............kxk",
    "............kxXk",
    "...........kxXk.",
    "..........kxXk..",
    ".........kxXk...",
    "........kxXk....",
    ".......kxXk.....",
    "..kk..kxXk......",
    "..kykkxXk.......",
    "...kyyXk........",
    "...kkyyk........",
    "..kbk.kyk.......",
    ".kbk...kk.......",
    "kBk.............",
    "kk..............",
};

static const char *const HAMMER[SPR] = {
    "",
    "......kkkkkk....",
    ".....kxxxxxxk...",
    ".....kxXXXXxk...",
    ".....kxXXXXxk...",
    "......kkkbkk....",
    "........kbk.....",
    ".......kbk......",
    "......kbk.......",
    ".....kbk........",
    "....kbk.........",
    "...kBk..........",
    "..kBk...........",
    "..kk............",
};

static const char *const ARMOR_ART[SPR] = {
    "", "",
    "....kkk..kkk....",
    "...kAPk..kPAk...",
    "..kAPPkkkkPPAk..",
    ".kAPPPPPPPPPPak.",
    ".kPPkPPPPPPkPak.",
    ".kkkkPPPPPPkkkk.",
    "....kPPAPPPk....",
    "....kPPPPPak....",
    "....kPAPPPak....",
    "....kPPPPPak....",
    "....kaaaaaak....",
    "....kkkkkkkk....",
};

static const char *const STONE[SPR] = {
    "", "", "",
    "......kkkk......",
    ".....kOLLOk.....",
    "....kOLFFLOk....",
    "...kOLFFFFLOk...",
    "...kLFFFFFFLk...",
    "...kOLFFFFLOk...",
    "....kOLFFLOk....",
    ".....kOLLOk.....",
    "......kkkk......",
};

static const char *const BRAZIER_ART[2][SPR] = {
    {
        "......O.........",
        ".....OFO..O.....",
        "....OFFO.OFO....",
        "...OOFFFOFFO....",
        "...OFFFFFFFOO...",
        "..OOFFFFFFFFO...",
        "..kkkkkkkkkkkk..",
        "..kXGGGGGGGGXk..",
        "...kXGGGGGGXk...",
        "....kkXXXXkk....",
        ".....kX..Xk.....",
        "....kX....Xk....",
        "...kX......Xk...",
        "...kk......kk...",
    },
    {
        "........O.......",
        "...O...OFO......",
        "..OFO..OFFO.....",
        "..OFFOOFFFO.....",
        "..OOFFFFFFOOO...",
        "...OFFFFFFFFO...",
        "..kkkkkkkkkkkk..",
        "..kXGGGGGGGGXk..",
        "...kXGGGGGGXk...",
        "....kkXXXXkk....",
        ".....kX..Xk.....",
        "....kX....Xk....",
        "...kX......Xk...",
        "...kk......kk...",
    },
};

static const uint32_t ARMOR_TINT[A_KINDS] = { 0x9A6438, 0x8C9A7A, 0xA8B4C0, 0xD8E0E8 };

/* ---- 地形（手続き） ---- */

static uint32_t hash(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 374761393u + b * 668265263u + c * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static uint32_t mix(uint32_t a, uint32_t b, int t, int n)
{
    int r = (int)((a >> 16) & 255) * (n - t) / n + (int)((b >> 16) & 255) * t / n;
    int g = (int)((a >> 8) & 255) * (n - t) / n + (int)((b >> 8) & 255) * t / n;
    int bl = (int)(a & 255) * (n - t) / n + (int)(b & 255) * t / n;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static void put(sprite_t *s, int x, int y, uint32_t argb)
{
    if (x >= 0 && y >= 0 && x < SPR && y < SPR)
        s->px[y * SPR + x] = argb;
}

/* 床：玄武岩の板石。板の継ぎ目、左上の明るい縁、細かい粒 */
static void make_floor(sprite_t *s, int v)
{
    int off = (v & 1) ? 4 : 0;
    for (int y = 0; y < SPR; y++)
        for (int x = 0; x < SPR; x++) {
            int row = y / 8, sx = (x + off + row * 4) % 8, sy = y % 8;
            uint32_t c = 0x484A54;
            if (sx == 0 || sy == 0)
                c = 0x2E3038;                   /* 継ぎ目 */
            else if (sx == 1 || sy == 1)
                c = 0x585B66;                   /* 板の明るい縁 */
            uint32_t h = hash((uint32_t)x, (uint32_t)y, (uint32_t)v + 11u);
            if (c == 0x484A54 && h % 9 == 0)
                c = 0x3C3E47;
            if (c == 0x484A54 && h % 23 == 1)
                c = 0x5E6270;
            put(s, x, y, S(c));
        }
    if (v == 3) {
        /* 苔の生えた板 */
        for (int i = 0; i < 9; i++) {
            uint32_t h = hash((uint32_t)i, 7u, 99u);
            put(s, 9 + (int)(h % 5), 9 + (int)((h >> 8) % 5), S(i % 3 ? 0x4E6A34 : 0x5E7E3E));
        }
    }
}

/* 通路：踏み固めた砂利 */
static void make_corridor(sprite_t *s, int v)
{
    for (int y = 0; y < SPR; y++)
        for (int x = 0; x < SPR; x++) {
            uint32_t h = hash((uint32_t)x, (uint32_t)y, (uint32_t)v + 31u);
            uint32_t c = 0x34363E;
            if (h % 7 == 0)
                c = 0x464954;
            else if (h % 11 == 0)
                c = 0x2A2B31;
            put(s, x, y, S(c));
        }
}

/* 上から見た岩（壁の上の面）。床と見まちがえないよう、暗く、ざらつかせるだけにする */
static void make_wall_top(sprite_t *s, int v)
{
    for (int y = 0; y < SPR; y++)
        for (int x = 0; x < SPR; x++) {
            uint32_t h = hash((uint32_t)x / 2, (uint32_t)y / 2, (uint32_t)v + 51u);
            uint32_t c = 0x17181C;
            if (h % 5 == 0)
                c = 0x1F2025;
            else if (h % 7 == 0)
                c = 0x121316;
            put(s, x, y, S(c));
        }
}

/* 手前を向いた壁：玄武岩の柱（幅 4 ドット）。上の 3 ドットは柱の頭 */
static void make_wall_front(sprite_t *s, int v)
{
    for (int x = 0; x < SPR; x++) {
        int col = x / 4, cx = x % 4;
        uint32_t h = hash((uint32_t)col, (uint32_t)v, 77u);
        int joint = 6 + (int)(h % 6);       /* 柱の節の高さ */
        int top = (int)(h >> 8) % 2;        /* 柱の頭の高さをそろえない */
        for (int y = 0; y < SPR; y++) {
            uint32_t c;
            if (y < top)
                c = 0x1E1F24;
            else if (y < top + 3)
                c = cx == 0 ? 0x8A8E9A : 0x767A86;     /* 柱の頭：明るい */
            else if (cx == 0)
                c = 0x646874;                          /* 光の当たる左の縁 */
            else if (cx == 3)
                c = 0x2A2C34;                          /* 柱の間の影 */
            else
                c = 0x4A4E5A;
            if (y == joint && cx != 3)
                c = 0x34363F;
            if (y == SPR - 1)
                c = 0x26272E;                          /* 床との境の影 */
            put(s, x, y, S(c));
        }
    }
}

/* 戸口：壁の中の木の戸（開いている） */
static void make_door(sprite_t *s)
{
    make_wall_front(s, 1);
    for (int y = 3; y < SPR; y++)
        for (int x = 3; x < 13; x++) {
            uint32_t c;
            if (y == 3 || x == 3 || x == 12)
                c = 0x2A1C12;               /* 枠 */
            else if (x < 6)
                c = (x == 5) ? 0x3A2616 : 0x7A4E2C;   /* 開いた戸（左に寄せた板） */
            else
                c = 0x121116;               /* 奥の暗がり */
            if (y == 4 && x >= 6 && x <= 11)
                c = 0x1A191F;
            put(s, x, y, S(c));
        }
    put(s, 4, 9, S(0xC8A040));              /* 取っ手 */
}

/* 下りの階段：床にあいた穴に、奥へ暗くなる段 */
static void make_down(sprite_t *s)
{
    make_floor(s, 0);
    for (int y = 2; y < 15; y++)
        for (int x = 2; x < 14; x++) {
            uint32_t c;
            if (y == 2 || x == 2 || x == 13 || y == 14)
                c = 0x6A6E7A;               /* 穴の縁 */
            else {
                int step = (y - 3) / 3;     /* 0〜3 */
                int in = (y - 3) % 3;
                static const uint32_t tone[4] = { 0x5A5E6A, 0x3E414C, 0x272930, 0x131317 };
                c = in == 0 ? mix(tone[step], 0xFFFFFF, 1, 6) : tone[step];
                if (x < 3 + step || x > 12 - step)
                    c = 0x0C0C0F;           /* 段が奥ほど狭くなる */
            }
            put(s, x, y, S(c));
        }
}

/* 上りの階段：奥ほど高い段（奥の段ほど明るく、段の前の面は影） */
static void make_up(sprite_t *s)
{
    make_floor(s, 2);
    static const uint32_t tread[4] = { 0x8A8E9A, 0x737784, 0x5E616D, 0x4A4D58 };
    for (int i = 0; i < 4; i++) {
        int y0 = 2 + i * 3;
        for (int y = y0; y < y0 + 3; y++)
            for (int x = 3; x < 13; x++) {
                uint32_t c = y == y0 + 2 ? 0x24262C : tread[i];   /* 段の前の面 */
                if (y == y0 && x > 3 && x < 12)
                    c = mix(tread[i], 0xFFFFFF, 1, 5);             /* 段の縁 */
                if (x == 3 || x == 12)
                    c = 0x1E1F24;
                put(s, x, y, S(c));
            }
    }
    for (int x = 3; x < 13; x++)
        put(s, x, 14, S(0x1A1B20));
}

/* 浅い水：さざ波を 4 コマ */
static void make_water(sprite_t *s, int frame)
{
    for (int y = 0; y < SPR; y++)
        for (int x = 0; x < SPR; x++) {
            float w = sinf((float)x * 0.7f + (float)y * 0.35f + (float)frame * 1.5708f)
                    + sinf((float)y * 0.9f - (float)x * 0.3f - (float)frame * 1.5708f);
            uint32_t c = 0x1C4260;
            if (w > 1.35f)
                c = 0x5A9CC0;
            else if (w > 0.8f)
                c = 0x2E6488;
            else if (w < -1.4f)
                c = 0x15344C;
            put(s, x, y, S(c));
        }
}

/* 溶岩：割れ目の光がゆっくり動く 4 コマ（全部自分で光る） */
static void make_lava(sprite_t *s, int frame)
{
    float t = (float)frame * 1.5708f;
    for (int y = 0; y < SPR; y++)
        for (int x = 0; x < SPR; x++) {
            float v = sinf((float)x * 0.55f + t) * 0.6f + sinf((float)y * 0.7f - t * 0.5f) * 0.6f
                    + sinf((float)(x + y) * 0.4f + t * 0.7f) * 0.5f;
            uint32_t c;
            if (v > 1.1f)
                c = 0xFFD060;
            else if (v > 0.5f)
                c = 0xFF8A2A;
            else if (v > -0.3f)
                c = 0xD8481A;
            else
                c = 0x8A2412;
            put(s, x, y, G(c));
        }
}

/* ---- まとめ ---- */

static sprite_t tiles[TS_COUNT];
static sprite_t brazier[2];
static sprite_t player;
static sprite_t monsters[M_KINDS];
static sprite_t gold, fish, bread, scroll, stone;
static sprite_t weapons[W_KINDS];
static sprite_t armors[A_KINDS];
static sprite_t potions[POTION_LOOKS];

void sprites_init(void)
{
    for (int v = 0; v < 4; v++)
        make_floor(&tiles[TS_FLOOR + v], v);
    for (int v = 0; v < 2; v++) {
        make_corridor(&tiles[TS_CORRIDOR + v], v);
        make_wall_top(&tiles[TS_WALL_TOP + v], v);
    }
    for (int v = 0; v < 4; v++)
        make_wall_front(&tiles[TS_WALL_FRONT + v], v);
    make_door(&tiles[TS_DOOR]);
    make_down(&tiles[TS_DOWN]);
    make_up(&tiles[TS_UP]);
    for (int f = 0; f < 4; f++) {
        make_water(&tiles[TS_WATER + f], f);
        make_lava(&tiles[TS_LAVA + f], f);
    }
    build(&brazier[0], BRAZIER_ART[0]);
    build(&brazier[1], BRAZIER_ART[1]);
    build(&player, PLAYER);
    for (int k = 0; k < M_KINDS; k++)
        build(&monsters[k], MONSTER_ART[k]);
    build(&gold, GOLD);
    build(&fish, FISH);
    build(&bread, BREAD);
    build(&scroll, SCROLL);
    build(&stone, STONE);
    build(&weapons[W_DAGGER], DAGGER);
    build(&weapons[W_AXE], AXE);
    build(&weapons[W_SWORD], SWORD);
    build(&weapons[W_HAMMER], HAMMER);
    for (int a = 0; a < A_KINDS; a++) {
        tint_rgb = ARMOR_TINT[a];
        build(&armors[a], ARMOR_ART);
    }
    for (int p = 0; p < POTION_LOOKS; p++) {
        tint_rgb = game_potion_look_rgb(p);
        build(&potions[p], POTION);
    }
}

const sprite_t *spr_tile(int ts)
{
    return &tiles[ts < 0 || ts >= TS_COUNT ? 0 : ts];
}

const sprite_t *spr_brazier(int frame)
{
    return &brazier[frame & 1];
}

const sprite_t *spr_player(void)
{
    return &player;
}

const sprite_t *spr_monster(mon_kind_t k)
{
    return &monsters[k];
}

const sprite_t *spr_item(const game_t *g, const item_t *it)
{
    switch (it->cls) {
    case IC_GOLD:   return &gold;
    case IC_FOOD:   return it->kind == 0 ? &fish : &bread;
    case IC_POTION: return &potions[g->potion_look[it->kind] % POTION_LOOKS];
    case IC_SCROLL: return &scroll;
    case IC_WEAPON: return &weapons[it->kind % W_KINDS];
    case IC_ARMOR:  return &armors[it->kind % A_KINDS];
    case IC_STONE:  return &stone;
    }
    return &gold;
}
