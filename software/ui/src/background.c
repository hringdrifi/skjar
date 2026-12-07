#include "background.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define W 1920
#define H 480

static lv_obj_t *image;
static lv_image_dsc_t aurora_dsc, steam_dsc, sport_dsc;
static uint8_t *aurora_px, *steam_px, *sport_px;
static const void *picture_src;     /* Picture の絵（PNG の名前か、オーロラ） */
static char png_src[512];

/* ぼんやりした光のかたまり（中心、広がり、色） */
typedef struct {
    float cx, cy, rx, ry;
    float r, g, b;
} glow_t;

static const glow_t glows[] = {
    {  380, 120, 520, 260, 0.05f, 0.55f, 0.55f },   /* 青緑 */
    { 1050, 380, 640, 240, 0.40f, 0.18f, 0.62f },   /* 紫 */
    { 1600,  90, 480, 230, 0.10f, 0.32f, 0.75f },   /* 青 */
    {  760, 300, 300, 160, 0.10f, 0.45f, 0.40f },   /* 青緑（小） */
};

static float clamp01(float v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

/* 段差（バンディング）を目立たなくするための、小さなゆらぎ */
static float dither(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((float)(h & 0xFF) / 255.0f - 0.5f) / 255.0f;
}

static void describe(lv_image_dsc_t *dsc, const uint8_t *px)
{
    memset(dsc, 0, sizeof *dsc);
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_XRGB8888;
    dsc->header.w = W;
    dsc->header.h = H;
    dsc->header.stride = W * 4;
    dsc->data_size = (uint32_t)W * H * 4;
    dsc->data = px;
}

static void draw_aurora(void)
{
    aurora_px = lv_malloc((size_t)W * H * 4);
    if (!aurora_px)
        return;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            /* 下地：左上から右下へ、暗い紺から少し明るい紺へ */
            float t = ((float)x / W + (float)y / H) * 0.5f;
            float r = 0.035f + 0.03f * t, g = 0.045f + 0.035f * t, b = 0.09f + 0.06f * t;
            for (size_t i = 0; i < sizeof glows / sizeof glows[0]; i++) {
                const glow_t *gl = &glows[i];
                float dx = (x - gl->cx) / gl->rx, dy = (y - gl->cy) / gl->ry;
                float w = expf(-(dx * dx + dy * dy)) * 0.55f;
                r += gl->r * w;
                g += gl->g * w;
                b += gl->b * w;
            }
            float d = dither(x, y);
            uint8_t *p = &aurora_px[((size_t)y * W + x) * 4];
            p[0] = (uint8_t)(clamp01(b + d) * 255.0f + 0.5f);     /* XRGB8888 は B G R X の順 */
            p[1] = (uint8_t)(clamp01(g + d) * 255.0f + 0.5f);
            p[2] = (uint8_t)(clamp01(r + d) * 255.0f + 0.5f);
            p[3] = 0xFF;
        }
    }
    describe(&aurora_dsc, aurora_px);
}

/* ---- Steam：焦げ茶の地に、噛み合った歯車 ----
 *
 * 歯車は、中心からの距離と角度で形を決める（歯、輪、スポーク、軸の穴）。縁は 1 px ぶんぼかす。
 * 上にボタンや字が載るので、全体を暗く、奥の歯車ほど暗く描く。 */

#define PI_F      3.14159265f
#define MODULE    13.0f     /* 歯の大きさ（ピッチ円の直径 ÷ 歯の数）。そろえると噛み合う */

typedef struct {
    int parent;             /* 噛み合う相手（前に並んだ歯車の番号）。-1 なら cx, cy に置く */
    float cx, cy;           /* parent が -1 のときの中心 */
    float dir;              /* 相手の中心から見た向き（度。右が 0、下が 90） */
    int teeth;
    int spokes;             /* 0 なら窓のない円盤 */
    float r, g, b;          /* 金属の色 */
    float shade;            /* 明るさ（奥のものほど小さく） */
} gear_def_t;

static const gear_def_t gear_defs[] = {
    /* 左の組 */
    { -1,  210, 330,    0, 36, 6, 0.80f, 0.60f, 0.24f, 0.50f },    /* 真鍮（大） */
    {  0,    0,   0,  -52, 14, 0, 0.74f, 0.42f, 0.24f, 0.60f },    /* 銅（小） */
    {  1,    0,   0,   12, 22, 5, 0.62f, 0.50f, 0.30f, 0.46f },    /* 青銅 */
    {  2,    0,   0,   64, 12, 0, 0.80f, 0.60f, 0.24f, 0.58f },
    /* 真ん中の組 */
    { -1,  960, 150,    0, 30, 5, 0.74f, 0.42f, 0.24f, 0.40f },    /* 銅（大） */
    {  4,    0,   0,  148, 16, 0, 0.80f, 0.60f, 0.24f, 0.52f },
    {  4,    0,   0,   20, 18, 4, 0.62f, 0.50f, 0.30f, 0.48f },
    {  6,    0,   0,   80, 26, 6, 0.80f, 0.60f, 0.24f, 0.42f },
    /* 右の組 */
    { -1, 1730, 260,    0, 40, 6, 0.80f, 0.60f, 0.24f, 0.48f },    /* 真鍮（大） */
    {  8,    0,   0, -150, 16, 0, 0.62f, 0.50f, 0.30f, 0.56f },
    {  9,    0,   0,  170, 24, 5, 0.74f, 0.42f, 0.24f, 0.46f },
    {  8,    0,   0,  118, 12, 0, 0.74f, 0.42f, 0.24f, 0.60f },
};
#define GEARS ((int)(sizeof gear_defs / sizeof gear_defs[0]))

typedef struct {
    float cx, cy, phase;
    float pitch, outer, root;       /* ピッチ円、歯先、歯底の半径 */
    float rim, hub, hole, spoke_w;  /* 窓の外と内、軸の穴、スポークの幅の半分 */
} gear_t;

static void place_gears(gear_t *gears)
{
    for (int i = 0; i < GEARS; i++) {
        const gear_def_t *d = &gear_defs[i];
        gear_t *g = &gears[i];
        g->pitch = MODULE * (float)d->teeth / 2.0f;
        g->outer = g->pitch + MODULE * 0.9f;
        g->root = g->pitch - MODULE * 1.1f;
        g->rim = g->root - MODULE * 1.3f;
        g->hub = g->pitch * 0.26f < 20.0f ? 20.0f : g->pitch * 0.26f;
        g->hole = g->pitch * 0.09f < 7.0f ? 7.0f : g->pitch * 0.09f;
        g->spoke_w = g->pitch * 0.075f;
        if (d->parent < 0) {
            g->cx = d->cx;
            g->cy = d->cy;
            g->phase = 0.1f * (float)i;
        } else {
            /* 相手の歯の山に、こちらの谷を合わせる */
            const gear_t *p = &gears[d->parent];
            float dir = d->dir * PI_F / 180.0f;
            float dist = p->pitch + g->pitch;
            g->cx = p->cx + dist * cosf(dir);
            g->cy = p->cy + dist * sinf(dir);
            float a = (float)gear_defs[d->parent].teeth * (dir - p->phase);
            g->phase = dir + PI_F - (PI_F - a) / (float)d->teeth;
        }
    }
}

/* 点（x, y）から、歯車の金属の縁までの距離（px。金属の中は負）。*nx, *ny にいちばん近い縁の
 * 外向きの向き（縁の光と影に使う）、*r_out, *th_out に中心からの距離と角度を入れる */
static float gear_distance(const gear_t *g, const gear_def_t *d, float x, float y,
                           float *nx, float *ny, float *r_out, float *th_out)
{
    float dx = x - g->cx, dy = y - g->cy;
    float r = sqrtf(dx * dx + dy * dy);
    float th = atan2f(dy, dx);
    float ux = r > 0.01f ? dx / r : 1.0f, uy = r > 0.01f ? dy / r : 0.0f;
    *r_out = r;
    *th_out = th;

    /* 歯：山と谷を台形にする */
    float tooth = clamp01(0.5f + 1.5f * cosf((float)d->teeth * (th - g->phase)));
    float sd = r - (g->root + (g->outer - g->root) * tooth);
    *nx = ux;
    *ny = uy;

    /* 軸の穴 */
    float hole = g->hole - r;
    if (hole > sd) {
        sd = hole;
        *nx = -ux;
        *ny = -uy;
    }

    /* 窓：輪と軸の間を、スポークを残して抜く */
    if (d->spokes > 0 && r > g->hub && r < g->rim) {
        float step = 2.0f * PI_F / (float)d->spokes;
        float off = th - g->phase;
        off -= step * floorf(off / step + 0.5f);        /* いちばん近いスポークからの角度 */
        float win = r - g->hub;                         /* 軸の縁：金属は内側 */
        float wnx = ux, wny = uy;
        if (g->rim - r < win) {                         /* 輪の縁：金属は外側 */
            win = g->rim - r;
            wnx = -ux;
            wny = -uy;
        }
        float side = r * sinf(fabsf(off)) - g->spoke_w;
        if (side < win) {                               /* スポークの縁：金属はスポークの側 */
            win = side;
            float s = off < 0 ? -1.0f : 1.0f;
            wnx = -uy * s;
            wny = ux * s;
        }
        if (win > sd) {
            sd = win;
            *nx = wnx;
            *ny = wny;
        }
    }
    return sd;
}

static void draw_gear(float *rgb, const gear_t *g, const gear_def_t *d)
{
    const float lx = -0.6f, ly = -0.8f;         /* 光は左上から */
    const float shadow_dx = 6.0f, shadow_dy = 9.0f;
    int x0 = (int)(g->cx - g->outer) - 2, x1 = (int)(g->cx + g->outer + shadow_dx) + 14;
    int y0 = (int)(g->cy - g->outer) - 2, y1 = (int)(g->cy + g->outer + shadow_dy) + 14;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float *p = &rgb[((size_t)y * W + x) * 3];
            float nx, ny, r, th;

            /* 影：右下にずらした形を、ぼかして暗くする */
            float sd = gear_distance(g, d, (float)x - shadow_dx, (float)y - shadow_dy, &nx, &ny, &r, &th);
            float sh = clamp01(0.5f - sd / 12.0f) * 0.55f;
            p[0] *= 1.0f - sh;
            p[1] *= 1.0f - sh;
            p[2] *= 1.0f - sh;

            sd = gear_distance(g, d, (float)x, (float)y, &nx, &ny, &r, &th);
            float cover = clamp01(0.5f - sd);
            if (cover <= 0)
                continue;
            /* 旋盤で挽いた面：角度で明るさが変わり、細い輪の筋が入る */
            float light = 0.70f + 0.22f * cosf(2.0f * (th - 0.9f)) + 0.035f * sinf(r * 1.7f);
            /* 輪と軸は、少し盛り上げる */
            if (d->spokes > 0 && (r > g->rim || r < g->hub))
                light += 0.07f;
            /* 縁：光の側は明るく、反対は暗く */
            float edge = clamp01(1.0f + sd / 3.0f);
            light += edge * (nx * lx + ny * ly) * 0.38f;
            light *= d->shade;
            p[0] += (d->r * light - p[0]) * cover;
            p[1] += (d->g * light - p[1]) * cover;
            p[2] += (d->b * light - p[2]) * cover;
        }
    }
}

static void draw_steam(void)
{
    steam_px = lv_malloc((size_t)W * H * 4);
    float *rgb = lv_malloc((size_t)W * H * 3 * sizeof(float));
    if (!steam_px || !rgb) {
        if (steam_px)
            lv_free(steam_px);
        if (rgb)
            lv_free(rgb);
        steam_px = NULL;
        return;
    }
    /* 地：焦げ茶。横に流れる細かい筋（古い鉄板のむら）を入れ、端を暗くする */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            float streak = dither(x / 9, y) * 255.0f * 0.020f + dither(x / 3, y / 2) * 255.0f * 0.010f;
            float vx = ((float)x / W - 0.5f) * 2.0f, vy = ((float)y / H - 0.5f) * 2.0f;
            float v = 1.0f - 0.35f * (vx * vx * 0.6f + vy * vy * 0.4f);
            float *p = &rgb[((size_t)y * W + x) * 3];
            p[0] = (0.120f + streak) * v;
            p[1] = (0.078f + streak * 0.8f) * v;
            p[2] = (0.048f + streak * 0.6f) * v;
        }
    }
    static gear_t gears[sizeof gear_defs / sizeof gear_defs[0]];
    place_gears(gears);
    for (int i = 0; i < GEARS; i++)
        draw_gear(rgb, &gears[i], &gear_defs[i]);

    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const float *c = &rgb[((size_t)y * W + x) * 3];
            float d = dither(x, y);
            uint8_t *p = &steam_px[((size_t)y * W + x) * 4];
            p[0] = (uint8_t)(clamp01(c[2] + d) * 255.0f + 0.5f);     /* B G R X */
            p[1] = (uint8_t)(clamp01(c[1] + d) * 255.0f + 0.5f);
            p[2] = (uint8_t)(clamp01(c[0] + d) * 255.0f + 0.5f);
            p[3] = 0xFF;
        }
    }
    lv_free(rgb);
    describe(&steam_dsc, steam_px);
}

/* ---- Sport：カーボン織り（綾織り） ----
 *
 * 織り目：幅 TOW px の繊維の束が、2 つ上・2 つ下で交わる。上に出ている束の真ん中を明るく、端（潜る所）を
 * 暗くすると、織り目が斜めに並んで見える。その上に、斜めの照り（塗装のつや）を重ねる。
 * 赤いラインは背景には描かない（ヘッダーの下の縁に 1 本。ui.c の red_line）。 */

#define TOW       7         /* 繊維の束の幅（px） */

static void draw_sport(void)
{
    sport_px = lv_malloc((size_t)W * H * 4);
    if (!sport_px)
        return;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int cx = x / TOW, cy = y / TOW;
            float fx = (float)(x % TOW) / TOW, fy = (float)(y % TOW) / TOW;
            int k = (cx + cy) & 3;
            /* k が 0、1：縦の束が上。2、3：横の束が上。t は、上に出ている区間（2 マス）の中の位置 */
            bool warp = k < 2;
            float t = warp ? (float)k + fy : (float)(k - 2) + fx;
            float across = warp ? fx : fy;
            float v = 0.040f + 0.160f * sinf(PI_F * t / 2.0f);
            v *= 0.80f + 0.20f * sinf(PI_F * across);           /* 束の丸み */
            v *= warp ? 1.0f : 0.78f;                           /* 縦と横で、照り方が違う */
            /* 斜めの照りと、端の暗さ */
            float band = (float)x / W - 0.25f * (float)y / H - 0.42f;
            v *= 0.62f + 0.75f * expf(-band * band / 0.035f);
            float vx = ((float)x / W - 0.5f) * 2.0f, vy = ((float)y / H - 0.5f) * 2.0f;
            v *= 1.0f - 0.30f * (vx * vx * 0.6f + vy * vy * 0.4f);
            float r = v, g = v, b = v * 1.04f;

            float d = dither(x, y);
            uint8_t *p = &sport_px[((size_t)y * W + x) * 4];
            p[0] = (uint8_t)(clamp01(b + d) * 255.0f + 0.5f);     /* B G R X */
            p[1] = (uint8_t)(clamp01(g + d) * 255.0f + 0.5f);
            p[2] = (uint8_t)(clamp01(r + d) * 255.0f + 0.5f);
            p[3] = 0xFF;
        }
    }
    describe(&sport_dsc, sport_px);
}

void background_create(lv_obj_t *screen, const char *png_path)
{
    image = lv_image_create(screen);
    lv_obj_set_ignore_layout(image, true);               /* 画面の縦の並びに入れない */
    lv_obj_set_size(image, W, H);
    lv_obj_set_pos(image, 0, 0);
    lv_obj_set_clickable(image, false);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
    lv_obj_move_to_index(image, 0);                      /* 一番奥 */

    if (png_path) {
        /* LVGL のファイルの読み出し（stdio）は、頭に 'A:' を付けた名前で開く */
        snprintf(png_src, sizeof png_src, "A:%s", png_path);
        picture_src = png_src;
        fprintf(stderr, "background: %s\n", png_path);
    } else {
        draw_aurora();
        if (aurora_px)
            picture_src = &aurora_dsc;
    }
    lv_obj_set_hidden(image, true);
}

void background_show(background_kind_t kind)
{
    if (!image)
        return;
    const void *src = NULL;
    if (kind == BACKGROUND_PICTURE) {
        src = picture_src;
    } else if (kind == BACKGROUND_STEAM) {
        if (!steam_px)
            draw_steam();       /* 初めて出すときに描く（使わなければメモリを取らない） */
        if (steam_px)
            src = &steam_dsc;
    } else if (kind == BACKGROUND_SPORT) {
        if (!sport_px)
            draw_sport();
        if (sport_px)
            src = &sport_dsc;
    }
    if (src && lv_image_get_src(image) != src)
        lv_image_set_src(image, src);
    lv_obj_set_hidden(image, src == NULL);
}
