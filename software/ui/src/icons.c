#include "icons.h"

#include <math.h>
#include <string.h>

#define MAX_SIZE 64
#define SUB      4      /* 1 px を 4 × 4 に分けて、縁をなめらかにする */

/* 点 (px, py) から線分 (ax, ay)-(bx, by) までの距離 */
static float dist_to_segment(float px, float py, float ax, float ay, float bx, float by)
{
    float vx = bx - ax, vy = by - ay;
    float t = ((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float dx = px - (ax + t * vx), dy = py - (ay + t * vy);
    return sqrtf(dx * dx + dy * dy);
}

/* 点 (x, y) が、中心 (cx, cy)・半径 r の円の中か（どれも 1 辺に対する割合） */
static bool in_circle(float x, float y, float cx, float cy, float r)
{
    float dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

/* 太陽：中央の円と、8 本の光線（先の丸い線）。座標は 1 辺を 1 とした割合 */
static bool in_sun(float x, float y)
{
    if (in_circle(x, y, 0.5f, 0.5f, 0.22f))
        return true;
    const float r0 = 0.34f, r1 = 0.46f, half_w = 0.045f;
    for (int i = 0; i < 8; i++) {
        float a = (float)i * 3.14159265f / 4.0f;
        float ca = cosf(a), sa = sinf(a);
        if (dist_to_segment(x, y, 0.5f + ca * r0, 0.5f + sa * r0, 0.5f + ca * r1, 0.5f + sa * r1) <= half_w)
            return true;
    }
    return false;
}

/* パレット（見た目）：丸い板の右下に親指の切り欠き、絵の具の穴が 4 つ */
static bool in_palette(float x, float y)
{
    if (!in_circle(x, y, 0.5f, 0.5f, 0.46f))
        return false;
    if (in_circle(x, y, 0.80f, 0.76f, 0.17f))          /* 親指の切り欠き */
        return false;
    static const float dots[][2] = { { 0.30f, 0.34f }, { 0.50f, 0.22f }, { 0.71f, 0.34f }, { 0.28f, 0.58f } };
    for (size_t i = 0; i < sizeof dots / sizeof dots[0]; i++)
        if (in_circle(x, y, dots[i][0], dots[i][1], 0.085f))
            return false;
    return true;
}

/* ---- 天気 ---- */

/* 雲：丸 3 つと、下の平たいところ（先の丸い太線）。(ox, oy) だけずらし、s 倍にする。pad だけ太らせる
 * （晴れ時々曇りで、太陽と雲の間にすき間をあけるため） */
static bool in_cloud_at(float x, float y, float ox, float oy, float s, float pad)
{
    float u = (x - ox) / s, v = (y - oy) / s;
    pad /= s;
    return in_circle(u, v, 0.33f, 0.55f, 0.17f + pad) || in_circle(u, v, 0.53f, 0.42f, 0.23f + pad) ||
           in_circle(u, v, 0.72f, 0.57f, 0.15f + pad) ||
           dist_to_segment(u, v, 0.30f, 0.65f, 0.74f, 0.65f) <= 0.12f + pad;
}

static bool in_w_clear(float x, float y)
{
    return in_sun(x, y);
}

static bool in_w_partly(float x, float y)
{
    if (in_cloud_at(x, y, 0.14f, 0.14f, 0.86f, 0.0f))
        return true;
    if (in_cloud_at(x, y, 0.14f, 0.14f, 0.86f, 0.06f))
        return false;   /* 雲のまわりは空ける */
    return in_sun((x + 0.02f) / 0.64f, (y + 0.02f) / 0.64f);
}

static bool in_w_cloudy(float x, float y)
{
    return in_cloud_at(x, y, -0.04f, 0.0f, 1.08f, 0.0f);
}

static bool in_w_fog(float x, float y)
{
    return dist_to_segment(x, y, 0.18f, 0.34f, 0.82f, 0.34f) <= 0.05f ||
           dist_to_segment(x, y, 0.12f, 0.52f, 0.88f, 0.52f) <= 0.05f ||
           dist_to_segment(x, y, 0.22f, 0.70f, 0.78f, 0.70f) <= 0.05f;
}

/* 雨・雪・雷は、雲を上に寄せて、下に印を付ける */
static bool in_upper_cloud(float x, float y)
{
    return in_cloud_at(x, y, 0.0f, -0.14f, 1.0f, 0.0f);
}

static bool in_w_rain(float x, float y)
{
    if (in_upper_cloud(x, y))
        return true;
    for (int i = 0; i < 3; i++) {
        float x0 = 0.36f + 0.16f * (float)i;
        if (dist_to_segment(x, y, x0, 0.72f, x0 - 0.05f, 0.88f) <= 0.035f)
            return true;
    }
    return false;
}

static bool in_w_snow(float x, float y)
{
    return in_upper_cloud(x, y) || in_circle(x, y, 0.33f, 0.79f, 0.05f) || in_circle(x, y, 0.50f, 0.89f, 0.05f) ||
           in_circle(x, y, 0.67f, 0.79f, 0.05f);
}

static bool in_w_thunder(float x, float y)
{
    if (in_upper_cloud(x, y))
        return true;
    return dist_to_segment(x, y, 0.56f, 0.66f, 0.45f, 0.81f) <= 0.04f ||
           dist_to_segment(x, y, 0.45f, 0.81f, 0.59f, 0.81f) <= 0.04f ||
           dist_to_segment(x, y, 0.59f, 0.81f, 0.48f, 0.96f) <= 0.04f;
}

typedef struct {
    bool (*inside)(float x, float y);
    uint8_t px[MAX_SIZE * MAX_SIZE];
    lv_image_dsc_t dsc;
} icon_t;

static icon_t sun = { .inside = in_sun };
static icon_t palette = { .inside = in_palette };

/* 形の関数から、A8 の画像を描く（同じ大きさなら描き直さない） */
static const lv_image_dsc_t *render(icon_t *icon, int size)
{
    if (size > MAX_SIZE)
        size = MAX_SIZE;
    if (icon->dsc.header.w == (uint32_t)size)
        return &icon->dsc;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int hits = 0;
            for (int sy = 0; sy < SUB; sy++)
                for (int sx = 0; sx < SUB; sx++)
                    hits += icon->inside((x + (sx + 0.5f) / SUB) / size, (y + (sy + 0.5f) / SUB) / size);
            icon->px[y * size + x] = (uint8_t)(hits * 255 / (SUB * SUB));
        }
    }

    memset(&icon->dsc, 0, sizeof icon->dsc);
    icon->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    icon->dsc.header.cf = LV_COLOR_FORMAT_A8;
    icon->dsc.header.w = (uint32_t)size;
    icon->dsc.header.h = (uint32_t)size;
    icon->dsc.header.stride = (uint32_t)size;
    icon->dsc.data_size = (uint32_t)(size * size);
    icon->dsc.data = icon->px;
    return &icon->dsc;
}

const lv_image_dsc_t *icon_sun(int size)
{
    return render(&sun, size);
}

const lv_image_dsc_t *icon_palette(int size)
{
    return render(&palette, size);
}

/* Muse：ひと筆で書いた m。折れ線をつないで描く */
static bool in_muse(float x, float y)
{
    static const float p[][2] = {
        { 175, 308 }, { 285, 180 }, { 325, 158 }, { 337, 185 }, { 280, 505 }, { 292, 516 }, { 318, 495 },
        { 480, 215 }, { 522, 188 }, { 534, 215 }, { 495, 505 }, { 508, 516 }, { 535, 498 }, { 660, 280 },
        { 708, 255 }, { 716, 282 }, { 694, 490 }, { 712, 518 }, { 755, 500 }, { 855, 375 },
    };
    float u = 515 + (x - 0.5f) * 790, v = 338 + (y - 0.5f) * 790;
    for (size_t i = 0; i + 1 < sizeof p / sizeof p[0]; i++)
        if (dist_to_segment(u, v, p[i][0], p[i][1], p[i + 1][0], p[i + 1][1]) <= 35)
            return true;
    return false;
}

const lv_image_dsc_t *icon_muse(int size)
{
    static icon_t muse = { .inside = in_muse };
    return render(&muse, size);
}

/* 天気は、大きさ 2 通り（大・小）× 種類ごとに描いて覚えておく */
static icon_t weather_icons[2][ICON_WEATHER_COUNT];
static bool (*const weather_shapes[ICON_WEATHER_COUNT])(float, float) = {
    in_w_clear, in_w_partly, in_w_cloudy, in_w_fog, in_w_rain, in_w_snow, in_w_thunder,
};

const lv_image_dsc_t *icon_weather(icon_weather_t kind, int size)
{
    if (kind < 0 || kind >= ICON_WEATHER_COUNT)
        kind = ICON_WEATHER_CLOUDY;
    int slot = size >= 48 ? 1 : 0;
    icon_t *icon = &weather_icons[slot][kind];
    icon->inside = weather_shapes[kind];
    return render(icon, size);
}

/* ---- 技適マーク（特定無線設備の技術基準適合証明等に関する規則の様式第 7 号） ----
 *
 * 様式の図は、長さ A のます目の上に描いてある（e-Gov の添付の図 2FH00000086344.pdf）。図から読んだ寸法
 * （ます目の左上を原点、右・下が正、単位は A）：
 *   円：中心 (4, 4)、外の半径 3.0、線の幅 0.4（内の半径 2.6）
 *   右の切れ目：円は、右下の切れた端（Y = 5.0 の水平な切り口）から、右の斜めの棒の上の辺までがない
 *   斜めの棒（稲妻の形）：幅 0.4 の帯 2 本。左の帯は円の左から X = 4.2 まで、右の帯は X = 3.8 から円の
 *     右の外周まで。X 3.8〜4.2 の段で 2 本がつながる（Z の字）。右の帯は左の帯を 0.9 下げたもの。傾きは図から読んで約 0.23（X が 1 増えると Y が 0.23 上がる）
 *   横棒 2 本：X 2.4〜5.6、Y 4.2〜4.7 と 5.0〜5.5（幅 0.5、間 0.3）
 *   縦棒：X 3.7〜4.3（幅 0.6）、下の横棒から Y 6.3 まで
 * 傾きと、斜めの帯の位置（0.9 下げる、左の帯の上の辺が X = 4 で Y 2.68）は、図の寸法の書き込みがなく、ます目
 * から読んだ値。外形（6A × 6A）の中で描く */
#define GITEKI_MAX   192
#define GITEKI_SLOPE 0.23f

static float giteki_band_top(float X, bool right)
{
    return 2.68f + GITEKI_SLOPE * (4.0f - X) + (right ? 0.9f : 0.0f);
}

static bool in_giteki(float x, float y)
{
    float X = 1.0f + x * 6.0f, Y = 1.0f + y * 6.0f;    /* 6A 四方の外形 → ます目の座標 */
    float dx = X - 4.0f, dy = Y - 4.0f, r2 = dx * dx + dy * dy;
    if (r2 > 3.0f * 3.0f)
        return false;
    float top_r = giteki_band_top(X, true);
    /* 円の線（右の切れ目を除く） */
    if (r2 >= 2.6f * 2.6f && !(X > 4.0f && Y > top_r && Y < 5.0f))
        return true;
    /* 斜めの帯（幅 0.4） */
    float top_l = giteki_band_top(X, false);
    if (X <= 4.2f && Y >= top_l && Y <= top_l + 0.4f)
        return true;
    if (X >= 3.8f && Y >= top_r && Y <= top_r + 0.4f)
        return true;
    if (X >= 3.8f && X <= 4.2f && Y >= top_l && Y <= top_r + 0.4f)   /* 2 本の帯をつなぐ段（Z の字） */
        return true;
    /* 横棒 2 本と縦棒 */
    if (X >= 2.4f && X <= 5.6f && ((Y >= 4.2f && Y <= 4.7f) || (Y >= 5.0f && Y <= 5.5f)))
        return true;
    if (X >= 3.7f && X <= 4.3f && Y >= 5.5f && Y <= 6.3f)
        return true;
    return false;
}

static uint8_t giteki_px[GITEKI_MAX * GITEKI_MAX];
static lv_image_dsc_t giteki_dsc;

const lv_image_dsc_t *icon_giteki(int size)
{
    if (size > GITEKI_MAX)
        size = GITEKI_MAX;
    if (giteki_dsc.header.w == (uint32_t)size)
        return &giteki_dsc;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int hits = 0;
            for (int sy = 0; sy < SUB; sy++)
                for (int sx = 0; sx < SUB; sx++)
                    hits += in_giteki((x + (sx + 0.5f) / SUB) / size, (y + (sy + 0.5f) / SUB) / size);
            giteki_px[y * size + x] = (uint8_t)(hits * 255 / (SUB * SUB));
        }
    }
    memset(&giteki_dsc, 0, sizeof giteki_dsc);
    giteki_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    giteki_dsc.header.cf = LV_COLOR_FORMAT_A8;
    giteki_dsc.header.w = (uint32_t)size;
    giteki_dsc.header.h = (uint32_t)size;
    giteki_dsc.header.stride = (uint32_t)size;
    giteki_dsc.data_size = (uint32_t)(size * size);
    giteki_dsc.data = giteki_px;
    return &giteki_dsc;
}

icon_weather_t icon_weather_from_wmo(int code)
{
    if (code <= 0)
        return ICON_WEATHER_CLEAR;
    if (code <= 2)
        return ICON_WEATHER_PARTLY;
    if (code == 3)
        return ICON_WEATHER_CLOUDY;
    if (code == 45 || code == 48)
        return ICON_WEATHER_FOG;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86)
        return ICON_WEATHER_SNOW;
    if (code >= 95)
        return ICON_WEATHER_THUNDER;
    if (code >= 51)
        return ICON_WEATHER_RAIN;     /* 霧雨、雨、着氷性の雨、にわか雨 */
    return ICON_WEATHER_CLOUDY;
}

lv_obj_t *icon_create(lv_obj_t *parent, const lv_image_dsc_t *icon, lv_color_t color)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, icon);
    lv_obj_set_style_image_recolor(img, color, 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    return img;
}
