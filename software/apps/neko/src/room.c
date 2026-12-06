#include "room.h"

#include <math.h>
#include <string.h>

#define RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

#define WOOD       RGB(122, 82, 53)
#define WOOD_DARK  RGB(86, 56, 38)
#define PLANK      RGB(160, 108, 66)
#define INK        RGB(40, 30, 40)

void room_dot(uint32_t *fb, int x, int y, uint32_t rgb)
{
    if (x >= 0 && x < ROOM_W && y >= 0 && y < ROOM_H)
        fb[y * ROOM_W + x] = rgb;
}

void room_rect(uint32_t *fb, int x0, int y0, int x1, int y1, uint32_t rgb)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > ROOM_W - 1) x1 = ROOM_W - 1;
    if (y1 > ROOM_H - 1) y1 = ROOM_H - 1;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++)
            fb[y * ROOM_W + x] = rgb;
    }
}

/* 観葉植物（G：葉、D：葉の筋、U：鉢のふち、T：鉢） */
static const char *const PLANT[] = {
    ".......GG...........",
    "......GGDG......GG..",
    "......GGDG.....GGDG.",
    ".GG....GDG.....GDGG.",
    "GGDG...GDG....GGDG..",
    "GDGG...GDGG...GDG...",
    ".GDGG..GGDG..GGDG...",
    "..GDG...GDG..GDG....",
    "..GGDG..GDG.GGDG....",
    "...GDGG.GDG.GDG.....",
    "....GDG.GDGGGDG.....",
    "....GGDGGDGGDG......",
    ".....GGDGDGDGG......",
    "......GDGDGDG.......",
    "....UUUUUUUUUUU.....",
    "....UUUUUUUUUUU.....",
    ".....TTTTTTTTT......",
    ".....TTTTTTTTT......",
    ".....TTTTTTTTT......",
    "......TTTTTTT.......",
    "......TTTTTTT.......",
};

static void draw_plant(uint32_t *fb, int x, int y)
{
    for (int r = 0; r < (int)(sizeof PLANT / sizeof PLANT[0]); r++) {
        for (int c = 0; PLANT[r][c]; c++) {
            switch (PLANT[r][c]) {
            case 'G': room_dot(fb, x + c, y + r, RGB(88, 168, 104)); break;
            case 'D': room_dot(fb, x + c, y + r, RGB(60, 130, 78)); break;
            case 'U': room_dot(fb, x + c, y + r, RGB(232, 140, 96)); break;
            case 'T': room_dot(fb, x + c, y + r, RGB(214, 120, 80)); break;
            default: break;
            }
        }
    }
}

static void draw_window(uint32_t *fb, bool night)
{
    const int fx = 44, fy = 8;
    room_rect(fb, fx - 2, fy - 2, fx + 49, fy + 31, WOOD);
    uint32_t sky = night ? RGB(36, 44, 92) : RGB(140, 208, 240);
    room_rect(fb, fx, fy, fx + 47, fy + 29, sky);
    if (night) {
        static const int stars[][2] = { {6, 5}, {20, 11}, {30, 20}, {12, 22}, {42, 17}, {16, 3} };
        for (int i = 0; i < (int)(sizeof stars / sizeof stars[0]); i++)
            room_dot(fb, fx + stars[i][0], fy + stars[i][1], RGB(255, 250, 200));
        /* 三日月 */
        room_rect(fb, fx + 34, fy + 4, fx + 39, fy + 9, RGB(255, 244, 180));
        room_rect(fb, fx + 36, fy + 4, fx + 39, fy + 7, sky);
        room_rect(fb, fx, fy + 25, fx + 47, fy + 29, RGB(28, 52, 60));
        room_rect(fb, fx + 8, fy + 23, fx + 24, fy + 25, RGB(28, 52, 60));
    } else {
        static const int clouds[][3] = { {5, 6, 12}, {28, 12, 13} };
        for (int i = 0; i < 2; i++) {
            int cx = fx + clouds[i][0], cy = fy + clouds[i][1], cw = clouds[i][2];
            room_rect(fb, cx, cy, cx + cw, cy + 2, RGB(255, 255, 255));
            room_rect(fb, cx + 3, cy - 2, cx + cw - 4, cy, RGB(255, 255, 255));
        }
        room_rect(fb, fx, fy + 25, fx + 47, fy + 29, RGB(120, 190, 110));    /* 遠くの丘 */
        room_rect(fb, fx + 8, fy + 23, fx + 24, fy + 25, RGB(120, 190, 110));
        room_rect(fb, fx + 30, fy + 24, fx + 42, fy + 25, RGB(120, 190, 110));
    }
    room_rect(fb, fx + 23, fy, fx + 24, fy + 29, WOOD);
    room_rect(fb, fx, fy + 14, fx + 47, fy + 15, WOOD);
    room_rect(fb, fx - 4, fy + 32, fx + 51, fy + 33, RGB(150, 104, 68));    /* 窓台 */
    /* カーテン */
    for (int i = 0; i < 2; i++) {
        int side = i ? fx + 46 : fx - 8;
        room_rect(fb, side, fy - 4, side + 9, fy + 30, RGB(226, 110, 120));
        room_rect(fb, side + 2, fy - 4, side + 3, fy + 30, RGB(200, 84, 98));
        room_rect(fb, side + 7, fy - 4, side + 7, fy + 30, RGB(200, 84, 98));
    }
    room_rect(fb, fx - 10, fy - 6, fx + 57, fy - 5, WOOD);
}

/* 時計の針：中心から、角度（0 が 12 時、時計回り）の向きに len ドット */
static void draw_hand(uint32_t *fb, float cx, float cy, float turn, int len, uint32_t rgb)
{
    float a = turn * 2.0f * 3.14159265f;
    for (int i = 0; i <= len * 2; i++) {
        float t = i / 2.0f;
        room_dot(fb, (int)floorf(cx + sinf(a) * t), (int)floorf(cy - cosf(a) * t), rgb);
    }
}

static void draw_clock(uint32_t *fb, int hour, int minute)
{
    room_rect(fb, 179, 11, 193, 25, WOOD);
    room_rect(fb, 180, 10, 192, 26, WOOD);
    room_rect(fb, 181, 12, 191, 24, RGB(255, 250, 240));
    room_dot(fb, 186, 13, RGB(170, 150, 140));
    room_dot(fb, 186, 23, RGB(170, 150, 140));
    room_dot(fb, 182, 18, RGB(170, 150, 140));
    room_dot(fb, 190, 18, RGB(170, 150, 140));
    draw_hand(fb, 186.5f, 18.5f, minute / 60.0f, 4, RGB(110, 90, 100));
    draw_hand(fb, 186.5f, 18.5f, ((hour % 12) + minute / 60.0f) / 12.0f, 3, INK);
    room_dot(fb, 186, 18, RGB(200, 60, 70));
}

static void draw_bookshelf(uint32_t *fb)
{
    static const uint32_t books[] = {
        RGB(214, 84, 84), RGB(240, 180, 80), RGB(90, 150, 200), RGB(110, 180, 120), RGB(180, 120, 200), RGB(240, 240, 230),
    };
    const int bx = 236;
    room_rect(fb, bx, 10, bx + 44, 55, WOOD);
    static const int shelves[] = { 12, 27, 42 };
    for (int shelf = 0; shelf < 3; shelf++) {
        int sy = shelves[shelf];
        room_rect(fb, bx + 2, sy, bx + 42, sy + 12, WOOD_DARK);
        int x = bx + 3;
        int i = shelf * 2;
        while (x < bx + 40) {
            int w = 2 + (i * 7 + shelf) % 3;
            int h = 9 + (i * 5) % 4;
            if (shelf == 1 && x > bx + 22)
                break;      /* 2 段目の右は鉢を置く */
            room_rect(fb, x, sy + 12 - h + 1, x + w - 1, sy + 12, books[i % 6]);
            x += w + (i % 4 == 3 ? 1 : 0);
            i++;
        }
    }
    room_rect(fb, bx + 30, 35, bx + 36, 39, RGB(214, 120, 80));
    room_rect(fb, bx + 31, 30, bx + 35, 34, RGB(88, 168, 104));
    room_rect(fb, bx + 33, 28, bx + 33, 30, RGB(88, 168, 104));
}

#define LAMP_X 300
#define LAMP_Y 22

static void draw_lamp(uint32_t *fb, bool lit)
{
    uint32_t shade = lit ? RGB(255, 232, 150) : RGB(240, 206, 140);
    room_rect(fb, 300, 26, 301, 70, RGB(90, 70, 60));
    room_rect(fb, 295, 70, 306, 71, RGB(90, 70, 60));
    room_rect(fb, 293, 16, 308, 27, shade);
    room_rect(fb, 295, 14, 306, 15, shade);
    room_rect(fb, 293, 26, 308, 27, RGB(232, 180, 96));
}

static void draw_base(uint32_t *fb, bool night, int hour, int minute)
{
    /* 壁（縦じまの壁紙）、腰板、巾木 */
    room_rect(fb, 0, 0, ROOM_W - 1, 55, RGB(244, 228, 200));
    for (int x = 0; x < ROOM_W; x += 16)
        room_rect(fb, x, 0, x + 7, 55, RGB(236, 216, 184));
    room_rect(fb, 0, 42, ROOM_W - 1, 53, RGB(214, 186, 150));
    room_rect(fb, 0, 42, ROOM_W - 1, 42, RGB(190, 160, 124));
    room_rect(fb, 0, 54, ROOM_W - 1, 55, WOOD);

    /* 床（板の継ぎ目） */
    room_rect(fb, 0, 56, ROOM_W - 1, ROOM_H - 1, RGB(186, 132, 84));
    room_rect(fb, 0, 63, ROOM_W - 1, 63, PLANK);
    room_rect(fb, 0, 71, ROOM_W - 1, 71, PLANK);
    int i = 0;
    for (int x = 10; x < ROOM_W; x += 46, i++) {
        int odd = i % 2;
        room_rect(fb, x + odd * 20, 56, x + odd * 20, 62, PLANK);
        room_rect(fb, x + 23 - odd * 9, 64, x + 23 - odd * 9, 70, PLANK);
        room_rect(fb, x + 8, 72, x + 8, 79, PLANK);
    }

    draw_window(fb, night);

    /* 額（魚の絵） */
    room_rect(fb, 128, 12, 153, 30, WOOD);
    room_rect(fb, 130, 14, 151, 28, RGB(200, 232, 240));
    room_rect(fb, 135, 19, 144, 23, RGB(240, 140, 90));
    room_rect(fb, 137, 18, 142, 24, RGB(240, 140, 90));
    room_rect(fb, 145, 18, 147, 24, RGB(240, 140, 90));
    room_rect(fb, 145, 20, 145, 22, RGB(200, 232, 240));
    room_dot(fb, 137, 20, INK);

    draw_clock(fb, hour, minute);
    draw_bookshelf(fb);
    draw_plant(fb, 6, 52);
    draw_lamp(fb, night);

    /* ラグ */
    room_rect(fb, 108, 63, 212, 77, RGB(206, 92, 110));
    room_rect(fb, 110, 62, 210, 78, RGB(206, 92, 110));
    room_rect(fb, 112, 65, 208, 75, RGB(232, 150, 160));
    room_rect(fb, 115, 67, 205, 73, RGB(206, 92, 110));

    /* 猫ベッド */
    room_rect(fb, 62, 66, 96, 76, RGB(110, 140, 200));
    room_rect(fb, 64, 64, 94, 77, RGB(110, 140, 200));
    room_rect(fb, 67, 67, 91, 73, RGB(220, 230, 250));

    /* ごはんの皿（ラグの右） */
    room_rect(fb, 218, 67, 231, 70, RGB(230, 230, 240));
    room_rect(fb, 219, 71, 230, 71, RGB(200, 200, 214));
    room_rect(fb, 220, 66, 229, 67, RGB(170, 110, 70));

    /* 毛糸玉 */
    room_rect(fb, 36, 71, 42, 77, RGB(240, 190, 80));
    room_rect(fb, 37, 70, 41, 78, RGB(240, 190, 80));
    room_rect(fb, 38, 72, 40, 72, RGB(214, 150, 50));
    room_rect(fb, 37, 75, 41, 75, RGB(214, 150, 50));
    room_rect(fb, 43, 77, 50, 77, RGB(240, 190, 80));

    if (!night)
        return;
    /* 夜：部屋を少し暗く青く。ランプのまわりは明るいまま（外へ向かってだんだん暗く）。窓の外は変えない */
    for (int y = 0; y < ROOM_H; y++) {
        for (int x = 0; x < ROOM_W; x++) {
            if (x >= 44 && x <= 91 && y >= 8 && y <= 37)
                continue;
            float dx = (float)(x - LAMP_X), dy = (float)(y - LAMP_Y) * 1.3f;
            float d = sqrtf(dx * dx + dy * dy);
            float light = d < 28 ? 1.0f : d > 90 ? 0.0f : 1.0f - (d - 28) / 62.0f;
            /* 段をつけて、ドット絵らしく */
            light = floorf(light * 4.0f + 0.5f) / 4.0f;
            float kr = 0.62f + 0.38f * light, kg = 0.64f + 0.36f * light, kb = 0.80f + 0.16f * light;
            uint32_t c = fb[y * ROOM_W + x];
            uint32_t r = (uint32_t)(((c >> 16) & 0xFF) * kr), g = (uint32_t)(((c >> 8) & 0xFF) * kg), b = (uint32_t)((c & 0xFF) * kb);
            fb[y * ROOM_W + x] = RGB(r, g, b);
        }
    }
}

void room_draw(uint32_t *fb, int hour, int minute)
{
    /* 部屋は分が変わったときだけ描き直す */
    static uint32_t cache[ROOM_W * ROOM_H];
    static int cached_hour = -1, cached_minute = -1;
    if (hour != cached_hour || minute != cached_minute) {
        bool night = hour < 6 || hour >= 18;
        draw_base(cache, night, hour, minute);
        cached_hour = hour;
        cached_minute = minute;
    }
    memcpy(fb, cache, sizeof cache);
}
