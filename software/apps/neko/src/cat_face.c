#include "cat_face.h"

#include <math.h>
#include <string.h>

/* ---- 色 ---- */

typedef struct {
    uint32_t fill;          /* 毛 */
    uint32_t outline;       /* 輪郭 */
    uint32_t stripe;        /* 縞（0 なら縞なし） */
    uint32_t inner_ear;     /* 耳の内側 */
    uint32_t muzzle;        /* 口のまわり */
    uint32_t line;          /* 口・閉じた目・眉・ひげ（黒猫では明るくする） */
} fur_t;

static const fur_t FURS[] = {
    { 0xF4A259, 0xB0622A, 0xD47A36, 0xF7B7A3, 0xFBE6CC, 0x4A2C1D },  /* 茶トラ */
    { 0xA9AFB7, 0x6A7079, 0x7D838C, 0xF2B5B5, 0xE8EAED, 0x2E3136 },  /* 灰色 */
    { 0x3A3A42, 0x18181D, 0x000000, 0xD98C9A, 0x52525C, 0xD5D5DC },  /* 黒 */
    { 0xF6F3EC, 0xB9B2A6, 0x000000, 0xF5B3B8, 0xFFFFFF, 0x4A4A50 },  /* 白 */
    { 0xEBD3AE, 0xAE8F63, 0xD0AE7E, 0xF4B9A8, 0xF8EDDA, 0x5A4632 },  /* クリーム */
    { 0xA9825A, 0x6A4B2E, 0x765637, 0xEBB0A0, 0xE9D6BE, 0x3A2A1C },  /* キジトラ */
};
#define FUR_COUNT ((int)(sizeof FURS / sizeof FURS[0]))

static const uint32_t IRISES[] = { 0x8BC34A, 0xF2C230, 0x64B5F6, 0xF09A3E };
#define IRIS_COUNT ((int)(sizeof IRISES / sizeof IRISES[0]))

#define NOSE_PINK   0xE88A9C
#define MOUTH_DARK  0x7E2432
#define TONGUE      0xF28B9B
#define PUPIL       0x16161A
#define WHITE       0xFFFFFF
#define BLUSH       0xFF8FA3

/* ---- 乱数 ---- */

static uint32_t next_rand(uint32_t *rng)
{
    *rng = *rng * 1664525u + 1013904223u;
    return *rng >> 8;
}

static int rand_int(uint32_t *rng, int n)
{
    return (int)(next_rand(rng) % (uint32_t)n);
}

static float rand_float(uint32_t *rng, float lo, float hi)
{
    return lo + (hi - lo) * (float)(next_rand(rng) & 0xFFFF) / 65535.0f;
}

void cat_face_random(cat_face_t *out, const cat_face_t *prev, uint32_t *rng)
{
    cat_face_t f;
    do {
        f.fur = rand_int(rng, FUR_COUNT);
        f.eyes = rand_int(rng, CAT_EYES_COUNT);
    } while (prev && !prev->hiss && f.fur == prev->fur && f.eyes == prev->eyes);
    f.iris = rand_int(rng, IRIS_COUNT);
    f.pupil = rand_float(rng, 0.15f, 1.0f);
    f.tilt = rand_float(rng, -12.0f, 12.0f);
    f.mouth = rand_float(rng, 0.35f, 1.0f);    /* 鳴いているので、口は開けている */
    f.blush = rand_int(rng, 10) < 4;
    f.hiss = false;
    *out = f;
}

void cat_face_hiss(cat_face_t *out, const cat_face_t *base, uint32_t *rng)
{
    *out = *base;
    out->hiss = true;
    out->tilt = rand_float(rng, -5.0f, 5.0f);
    out->mouth = 1.0f;
    out->blush = false;
}

/* ---- 塗り：距離（画素）でアンチエイリアス ---- */

typedef struct { float x, y; } pt_t;

static uint8_t *canvas;
static int canvas_stride;
static float rot_c = 1.0f, rot_s = 0.0f;    /* 首の傾き（顔の座標 → 画面） */
#define PIVOT_X 220.0f
#define PIVOT_Y 250.0f

static pt_t to_screen(pt_t p)
{
    float dx = p.x - PIVOT_X, dy = p.y - PIVOT_Y;
    return (pt_t){ PIVOT_X + dx * rot_c - dy * rot_s, PIVOT_Y + dx * rot_s + dy * rot_c };
}

static pt_t to_face(float x, float y)
{
    float dx = x - PIVOT_X, dy = y - PIVOT_Y;
    return (pt_t){ PIVOT_X + dx * rot_c + dy * rot_s, PIVOT_Y - dx * rot_s + dy * rot_c };
}

static void blend(int x, int y, uint32_t rgb, float a)
{
    if (a <= 0.0f)
        return;
    uint8_t *p = canvas + (size_t)y * canvas_stride + (size_t)x * 4;
    float da = p[3] / 255.0f;
    float oa = a + da * (1.0f - a);
    if (oa <= 0.0f)
        return;
    float src[3] = { (float)(rgb & 0xFF), (float)((rgb >> 8) & 0xFF), (float)((rgb >> 16) & 0xFF) };   /* B G R */
    for (int i = 0; i < 3; i++)
        p[i] = (uint8_t)((src[i] * a + p[i] * da * (1.0f - a)) / oa + 0.5f);
    p[3] = (uint8_t)(oa * 255.0f + 0.5f);
}

typedef float (*sdf_fn)(pt_t p, const void *arg);

/* 顔の座標の箱 [x0, x1] × [y0, y1] を囲む画面の範囲で、距離 sdf（内側が負）を塗る */
static void shade(float x0, float y0, float x1, float y1, sdf_fn sdf, const void *arg, uint32_t rgb, float alpha)
{
    pt_t c[4] = { to_screen((pt_t){x0, y0}), to_screen((pt_t){x1, y0}), to_screen((pt_t){x0, y1}), to_screen((pt_t){x1, y1}) };
    float minx = c[0].x, maxx = c[0].x, miny = c[0].y, maxy = c[0].y;
    for (int i = 1; i < 4; i++) {
        minx = fminf(minx, c[i].x); maxx = fmaxf(maxx, c[i].x);
        miny = fminf(miny, c[i].y); maxy = fmaxf(maxy, c[i].y);
    }
    int ix0 = (int)floorf(minx) - 1, ix1 = (int)ceilf(maxx) + 1;
    int iy0 = (int)floorf(miny) - 1, iy1 = (int)ceilf(maxy) + 1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > CAT_FACE_SIZE - 1) ix1 = CAT_FACE_SIZE - 1;
    if (iy1 > CAT_FACE_SIZE - 1) iy1 = CAT_FACE_SIZE - 1;
    for (int y = iy0; y <= iy1; y++) {
        for (int x = ix0; x <= ix1; x++) {
            float d = sdf(to_face(x + 0.5f, y + 0.5f), arg);
            float cov = 0.5f - d;
            if (cov <= 0.0f)
                continue;
            blend(x, y, rgb, (cov >= 1.0f ? 1.0f : cov) * alpha);
        }
    }
}

/* 楕円（近似の距離） */
typedef struct { float cx, cy, rx, ry; } ellipse_t;

static float sdf_ellipse(pt_t p, const void *arg)
{
    const ellipse_t *e = arg;
    float x = p.x - e->cx, y = p.y - e->cy;
    float k0 = sqrtf((x * x) / (e->rx * e->rx) + (y * y) / (e->ry * e->ry));
    float k1 = sqrtf((x * x) / (e->rx * e->rx * e->rx * e->rx) + (y * y) / (e->ry * e->ry * e->ry * e->ry));
    if (k1 < 1e-6f)
        return -fminf(e->rx, e->ry);
    return k0 * (k0 - 1.0f) / k1;
}

static void ellipse(float cx, float cy, float rx, float ry, uint32_t rgb, float alpha)
{
    ellipse_t e = { cx, cy, rx, ry };
    shade(cx - rx, cy - ry, cx + rx, cy + ry, sdf_ellipse, &e, rgb, alpha);
}

/* 三角形（凸。辺の直線までの距離の最大） */
typedef struct { pt_t p[3]; } tri_t;

static float sdf_tri(pt_t p, const void *arg)
{
    const tri_t *t = arg;
    /* 向きをそろえる（時計回りでも反時計回りでもよい） */
    float area = (t->p[1].x - t->p[0].x) * (t->p[2].y - t->p[0].y) - (t->p[1].y - t->p[0].y) * (t->p[2].x - t->p[0].x);
    float sign = area > 0 ? 1.0f : -1.0f;
    float d = -1e9f;
    for (int i = 0; i < 3; i++) {
        pt_t a = t->p[i], b = t->p[(i + 1) % 3];
        float ex = b.x - a.x, ey = b.y - a.y;
        float len = sqrtf(ex * ex + ey * ey);
        if (len < 1e-6f)
            continue;
        /* 外向きの法線で測った距離 */
        float dist = sign * ((p.x - a.x) * ey - (p.y - a.y) * ex) / len;
        d = fmaxf(d, dist);
    }
    return d;
}

static void triangle(pt_t a, pt_t b, pt_t c, uint32_t rgb, float alpha)
{
    tri_t t = { { a, b, c } };
    shade(fminf(a.x, fminf(b.x, c.x)), fminf(a.y, fminf(b.y, c.y)),
          fmaxf(a.x, fmaxf(b.x, c.x)), fmaxf(a.y, fmaxf(b.y, c.y)), sdf_tri, &t, rgb, alpha);
}

/* 線（端の丸い太線） */
typedef struct { pt_t a, b; float r; } capsule_t;

static float sdf_capsule(pt_t p, const void *arg)
{
    const capsule_t *c = arg;
    float px = p.x - c->a.x, py = p.y - c->a.y;
    float bx = c->b.x - c->a.x, by = c->b.y - c->a.y;
    float bb = bx * bx + by * by;
    float h = bb > 0 ? (px * bx + py * by) / bb : 0;
    if (h < 0) h = 0;
    if (h > 1) h = 1;
    float dx = px - bx * h, dy = py - by * h;
    return sqrtf(dx * dx + dy * dy) - c->r;
}

static void line(pt_t a, pt_t b, float width, uint32_t rgb, float alpha)
{
    capsule_t c = { a, b, width / 2 };
    shade(fminf(a.x, b.x) - c.r, fminf(a.y, b.y) - c.r, fmaxf(a.x, b.x) + c.r, fmaxf(a.y, b.y) + c.r,
          sdf_capsule, &c, rgb, alpha);
}

/* 弧（角度は度。0 が右、90 が下。a0 から a1 へ時計回り） */
typedef struct { float cx, cy, r, a0, a1, hw; } arc_t;

static float sdf_arc(pt_t p, const void *arg)
{
    const arc_t *a = arg;
    float x = p.x - a->cx, y = p.y - a->cy;
    float ang = atan2f(y, x) * 180.0f / 3.14159265f;
    float span = a->a1 - a->a0;
    float rel = fmodf(ang - a->a0 + 720.0f, 360.0f);
    if (rel <= span)
        return fabsf(sqrtf(x * x + y * y) - a->r) - a->hw;
    float d = 1e9f;
    float ends[2] = { a->a0, a->a1 };
    for (int i = 0; i < 2; i++) {
        float t = ends[i] * 3.14159265f / 180.0f;
        float ex = a->cx + a->r * cosf(t), ey = a->cy + a->r * sinf(t);
        d = fminf(d, sqrtf((p.x - ex) * (p.x - ex) + (p.y - ey) * (p.y - ey)));
    }
    return d - a->hw;
}

static void arc(float cx, float cy, float r, float a0, float a1, float width, uint32_t rgb)
{
    arc_t a = { cx, cy, r, a0, a1, width / 2 };
    float m = r + width;
    shade(cx - m, cy - m, cx + m, cy + m, sdf_arc, &a, rgb, 1.0f);
}

static pt_t P(float x, float y)
{
    return (pt_t){ x, y };
}

static pt_t mirror(pt_t p)
{
    return P(CAT_FACE_SIZE - p.x, p.y);
}

/* 輪郭つきの三角形（左と、左右反転した右） */
static void tri_pair(pt_t a, pt_t b, pt_t c, uint32_t fill, uint32_t outline, float outline_w)
{
    for (int side = 0; side < 2; side++) {
        pt_t p[3] = { a, b, c };
        if (side) {
            for (int i = 0; i < 3; i++)
                p[i] = mirror(p[i]);
        }
        if (outline_w > 0) {
            for (int i = 0; i < 3; i++)
                line(p[i], p[(i + 1) % 3], outline_w, outline, 1.0f);
        }
        triangle(p[0], p[1], p[2], fill, 1.0f);
    }
}

/* 三角形を重心に向かって縮める */
static void shrink(pt_t *a, pt_t *b, pt_t *c, float k, float dy)
{
    pt_t g = P((a->x + b->x + c->x) / 3, (a->y + b->y + c->y) / 3);
    pt_t *v[3] = { a, b, c };
    for (int i = 0; i < 3; i++)
        *v[i] = P(g.x + (v[i]->x - g.x) * k, g.y + (v[i]->y - g.y) * k + dy);
}

/* ---- 顔の部品 ---- */

#define HEAD_X 220.0f
#define HEAD_Y 250.0f
#define EYE_LX 150.0f
#define EYE_RX 290.0f
#define EYE_Y  232.0f

static void draw_open_eye(float cx, float cy, const cat_face_t *f, const fur_t *fur, bool sparkle)
{
    float rx = sparkle ? 35 : 31, ry = sparkle ? 39 : 35;
    ellipse(cx, cy, rx + 3, ry + 3, fur->outline == 0x18181D ? 0x0C0C0F : 0x2A2124, 1.0f);
    ellipse(cx, cy, rx, ry, IRISES[f->iris], 1.0f);
    if (sparkle) {
        ellipse(cx, cy + 2, 27, 31, PUPIL, 1.0f);
        ellipse(cx - 11, cy - 13, 11, 11, WHITE, 1.0f);
        ellipse(cx + 10, cy + 12, 6, 6, WHITE, 1.0f);
        ellipse(cx + 13, cy - 16, 3.5f, 3.5f, WHITE, 0.9f);
    } else {
        ellipse(cx, cy, 5 + 15 * f->pupil, ry - 4, PUPIL, 1.0f);
        ellipse(cx - 10, cy - 14, 8, 8, WHITE, 1.0f);
        ellipse(cx + 8, cy + 11, 4, 4, WHITE, 0.9f);
    }
}

static void draw_happy_eye(float cx, float cy, const fur_t *fur)
{
    arc(cx, cy + 14, 26, 205, 335, 8, fur->line);           /* ∩ */
}

static void draw_content_eye(float cx, float cy, const fur_t *fur)
{
    arc(cx, cy - 12, 25, 25, 155, 8, fur->line);            /* ∪ */
}

static void draw_eyes(const cat_face_t *f, const fur_t *fur)
{
    switch (f->eyes) {
    case CAT_EYES_HAPPY:
        draw_happy_eye(EYE_LX, EYE_Y, fur);
        draw_happy_eye(EYE_RX, EYE_Y, fur);
        break;
    case CAT_EYES_WINK:
        draw_open_eye(EYE_LX, EYE_Y, f, fur, false);
        /* つぶった目は ＞ の形 */
        line(P(EYE_RX + 24, EYE_Y - 18), P(EYE_RX - 16, EYE_Y), 8, fur->line, 1.0f);
        line(P(EYE_RX - 16, EYE_Y), P(EYE_RX + 24, EYE_Y + 16), 8, fur->line, 1.0f);
        break;
    case CAT_EYES_CONTENT:
        draw_content_eye(EYE_LX, EYE_Y, fur);
        draw_content_eye(EYE_RX, EYE_Y, fur);
        break;
    case CAT_EYES_SPARKLE:
        draw_open_eye(EYE_LX, EYE_Y, f, fur, true);
        draw_open_eye(EYE_RX, EYE_Y, f, fur, true);
        break;
    default:
        draw_open_eye(EYE_LX, EYE_Y, f, fur, false);
        draw_open_eye(EYE_RX, EYE_Y, f, fur, false);
        break;
    }
}

/* 威嚇の目：吊り上がった目と細い瞳。上の内側をまぶた（毛の色）で隠し、眉を引く */
static void draw_hiss_eye(float cx, bool right, const cat_face_t *f, const fur_t *fur)
{
    float s = right ? -1.0f : 1.0f;     /* 左目を基準に、右目は左右反転 */
    float cy = EYE_Y + 4;
    ellipse(cx, cy, 34, 31, 0x2A2124, 1.0f);
    ellipse(cx, cy, 31, 28, IRISES[f->iris], 1.0f);
    ellipse(cx, cy + 2, 4, 25, PUPIL, 1.0f);
    ellipse(cx - 9 * s, cy + 6, 5, 5, WHITE, 0.9f);
    /* まぶた：外の上（cx − 40, cy − 26）から内の下（cx + 44, cy + 2）の線より上を、毛の色で塗る */
    pt_t outer = P(cx - 40 * s, cy - 26), inner = P(cx + 44 * s, cy + 2);
    triangle(outer, inner, P(cx + 44 * s, cy - 50), fur->fill, 1.0f);
    triangle(outer, P(cx + 44 * s, cy - 50), P(cx - 40 * s, cy - 50), fur->fill, 1.0f);
    line(P(cx - 42 * s, cy - 28), P(cx + 46 * s, cy + 2), 10, fur->line, 1.0f);
}

static void draw_whiskers(const fur_t *fur, bool hiss)
{
    float a = 0.75f;
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < 3; i++) {
            pt_t from = P(150, 296 + i * 12);
            /* ふつうは横に広がり、威嚇では前（上）へ張る */
            pt_t to = hiss ? P(34, 262 + i * 28) : P(28, 278 + i * 26);
            if (side) {
                from = mirror(from);
                to = mirror(to);
            }
            line(from, to, 3.5f, fur->line, a);
        }
    }
}

static void draw_stripes(const fur_t *fur)
{
    if (!fur->stripe)
        return;
    /* おでこの M の字 */
    triangle(P(206, 118), P(216, 118), P(211, 170), fur->stripe, 1.0f);
    triangle(P(224, 118), P(234, 118), P(229, 170), fur->stripe, 1.0f);
    triangle(P(186, 124), P(196, 121), P(196, 160), fur->stripe, 1.0f);
    triangle(P(244, 121), P(254, 124), P(244, 160), fur->stripe, 1.0f);
    /* ほおの縞 */
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < 2; i++) {
            pt_t a = P(56, 238 + i * 26), b = P(98, 246 + i * 22);
            if (side) {
                a = mirror(a);
                b = mirror(b);
            }
            line(a, b, 9, fur->stripe, 1.0f);
        }
    }
}

static void draw_nose(const fur_t *fur)
{
    line(P(207, 277), P(233, 277), 4, fur->outline, 1.0f);
    triangle(P(206, 276), P(234, 276), P(220, 293), NOSE_PINK, 1.0f);
}

static void draw_normal(const cat_face_t *f, const fur_t *fur)
{
    /* 耳 */
    pt_t a = P(118, 138), b = P(62, 205), c = P(72, 42);
    tri_pair(a, b, c, fur->fill, fur->outline, 12);
    shrink(&a, &b, &c, 0.58f, 10);
    tri_pair(a, b, c, fur->inner_ear, 0, 0);

    /* 頭 */
    ellipse(HEAD_X, HEAD_Y, 176, 146, fur->outline, 1.0f);
    ellipse(HEAD_X, HEAD_Y, 170, 140, fur->fill, 1.0f);
    draw_stripes(fur);

    /* 口のまわりと、ほっぺ */
    ellipse(198, 302, 32, 24, fur->muzzle, 1.0f);
    ellipse(242, 302, 32, 24, fur->muzzle, 1.0f);
    if (f->blush) {
        ellipse(112, 290, 26, 14, BLUSH, 0.45f);
        ellipse(328, 290, 26, 14, BLUSH, 0.45f);
    }

    draw_eyes(f, fur);

    /* 開けた口（鳴いている） */
    if (f->mouth > 0.05f) {
        float rx = 13 + 15 * f->mouth, ry = 9 + 19 * f->mouth;
        float cy = 306 + ry;
        ellipse(220, cy, rx + 3, ry + 3, fur->outline, 1.0f);
        ellipse(220, cy, rx, ry, MOUTH_DARK, 1.0f);
        ellipse(220, cy + ry * 0.45f, rx * 0.62f, ry * 0.45f, TONGUE, 1.0f);
    }
    /* ω */
    line(P(220, 290), P(220, 300), 4.5f, fur->line, 1.0f);
    arc(208, 300, 12, 0, 180, 4.5f, fur->line);
    arc(232, 300, 12, 0, 180, 4.5f, fur->line);

    draw_nose(fur);
    draw_whiskers(fur, false);
}

static void draw_hiss(const cat_face_t *f, const fur_t *fur)
{
    /* 伏せた耳：横に寝かせる */
    pt_t a = P(94, 158), b = P(56, 228), c = P(22, 136);
    tri_pair(a, b, c, fur->fill, fur->outline, 12);
    shrink(&a, &b, &c, 0.55f, 6);
    tri_pair(a, b, c, fur->inner_ear, 0, 0);

    /* 逆立った毛（ほおの外のとげ） */
    tri_pair(P(64, 236), P(22, 262), P(70, 286), fur->fill, fur->outline, 8);
    tri_pair(P(68, 282), P(28, 316), P(96, 330), fur->fill, fur->outline, 8);

    /* 頭（少しふくらませる） */
    ellipse(HEAD_X, HEAD_Y, 180, 146, fur->outline, 1.0f);
    ellipse(HEAD_X, HEAD_Y, 174, 140, fur->fill, 1.0f);
    draw_stripes(fur);

    draw_hiss_eye(EYE_LX, false, f, fur);
    draw_hiss_eye(EYE_RX, true, f, fur);

    /* 鼻のしわ */
    line(P(202, 262), P(196, 248), 4, fur->line, 0.8f);
    line(P(238, 262), P(244, 248), 4, fur->line, 0.8f);
    line(P(212, 258), P(209, 244), 4, fur->line, 0.8f);
    line(P(228, 258), P(231, 244), 4, fur->line, 0.8f);

    /* 大きく開けた口と舌。上唇（口のまわり）を上にかぶせる */
    ellipse(220, 338, 62, 50, fur->outline, 1.0f);
    ellipse(220, 338, 58, 46, MOUTH_DARK, 1.0f);
    ellipse(220, 368, 34, 17, TONGUE, 1.0f);
    ellipse(190, 300, 38, 26, fur->muzzle, 1.0f);
    ellipse(250, 300, 38, 26, fur->muzzle, 1.0f);
    /* 牙：上は長く、下は短く */
    tri_pair(P(176, 318), P(194, 320), P(184, 352), WHITE, 0, 0);
    tri_pair(P(190, 384), P(202, 384), P(196, 366), WHITE, 0, 0);
    line(P(220, 292), P(220, 306), 4.5f, fur->line, 1.0f);

    draw_nose(fur);
    draw_whiskers(fur, true);
}

void cat_face_draw(const cat_face_t *face, uint8_t *px, int stride)
{
    canvas = px;
    canvas_stride = stride;
    for (int y = 0; y < CAT_FACE_SIZE; y++)
        memset(px + (size_t)y * stride, 0, (size_t)CAT_FACE_SIZE * 4);
    float t = face->tilt * 3.14159265f / 180.0f;
    rot_c = cosf(t);
    rot_s = sinf(t);

    int fi = face->fur;
    if (fi < 0 || fi >= FUR_COUNT)
        fi = 0;
    const fur_t *fur = &FURS[fi];
    if (face->hiss)
        draw_hiss(face, fur);
    else
        draw_normal(face, fur);
}
