#include "stroke.h"

#include <math.h>

#define HALF_WIDTH  4.8f        /* 線の太さの半分 */
#define REST        8.0f        /* 止まっているときのうねりの幅 */
#define REST_WAVE   96.0f
#define PI_F        3.14159265f

static lv_obj_t *canvas;
static lv_draw_buf_t *buf;
static int width;
static lv_color_t line_color, back_color;
static float amplitude = 16.0f, speed = 1.2f, phase;

lv_obj_t *stroke_create(lv_obj_t *parent, int w, lv_color_t line, lv_color_t background)
{
    width = w;
    line_color = line;
    back_color = background;
    buf = lv_draw_buf_create((uint32_t)w, STROKE_H, LV_COLOR_FORMAT_XRGB8888, 0);
    canvas = lv_canvas_create(parent);
    if (buf)
        lv_canvas_set_draw_buf(canvas, buf);
    return canvas;
}

void stroke_set_color(lv_color_t line)
{
    line_color = line;
}

void stroke_set_sway(float a, float s)
{
    amplitude = a;
    speed = s;
}

void stroke_advance(float seconds)
{
    phase += seconds * speed;
}

static float line_y(const stroke_scene_t *s, float x)
{
    float y = STROKE_Y + REST * sinf(x / REST_WAVE);
    if (s->sway > 0 && x > s->sway_from && x < s->sway_to) {
        /* 両端の点では 0 になるので、線は折れずにつながる。区間が短いときは幅も小さくする */
        float span = s->sway_to - s->sway_from;
        float v = sinf(PI_F * (x - s->sway_from) / span) * s->sway * LV_MIN(1.0f, span / 300.0f);
        y += v * amplitude * (sinf(x / 60.0f - phase) + 0.35f * sinf(x / 28.0f - phase * 0.67f));
    }
    return y;
}

/* 1 点に色を重ねる。cover は 0〜1 */
static void blend(int x, int y, lv_color_t c, float cover)
{
    if (x < 0 || x >= width || y < 0 || y >= STROKE_H || cover <= 0)
        return;
    uint8_t *p = buf->data + (size_t)y * buf->header.stride + (size_t)x * 4;
    int a = cover >= 1 ? 256 : (int)(cover * 256);
    p[0] = (uint8_t)(p[0] + (((int)c.blue - p[0]) * a) / 256);
    p[1] = (uint8_t)(p[1] + (((int)c.green - p[1]) * a) / 256);
    p[2] = (uint8_t)(p[2] + (((int)c.red - p[2]) * a) / 256);
}

static void draw_dot(const stroke_scene_t *s, const stroke_dot_t *d)
{
    float cy = line_y(s, d->x);
    int r = (int)d->radius + 2;
    for (int y = (int)cy - r; y <= (int)cy + r; y++)
        for (int x = (int)d->x - r; x <= (int)d->x + r; x++) {
            float dx = (float)x + 0.5f - d->x, dy = (float)y + 0.5f - cy;
            blend(x, y, d->color, d->radius + 0.5f - sqrtf(dx * dx + dy * dy));
        }
}

void stroke_draw(const stroke_scene_t *s, bool sway_only)
{
    if (!buf)
        return;
    int from = 0, to = width;
    if (sway_only) {
        /* 端の点の内側まで。点は揺れないので、点ごと描き直しても形は変わらない */
        from = LV_MAX(0, (int)s->sway_from - 20);
        to = LV_MIN(width, (int)s->sway_to + 20);
    }
    if (from >= to)
        return;
    uint32_t back = lv_color_to_u32(back_color);
    for (int y = 0; y < STROKE_H; y++) {
        uint32_t *row = (uint32_t *)(void *)(buf->data + (size_t)y * buf->header.stride);
        for (int x = from; x < to; x++)
            row[x] = back;
    }
    float y0 = line_y(s, (float)from);
    for (int x = from; x < to && (float)x < s->end; x++) {
        float y1 = line_y(s, (float)x + 1);
        float cy = (y0 + y1) / 2, slope = y1 - y0;
        float half = HALF_WIDTH * sqrtf(1 + slope * slope);
        for (int y = (int)(cy - half) - 1; y <= (int)(cy + half) + 1; y++)
            blend(x, y, line_color, half + 0.5f - fabsf((float)y + 0.5f - cy));
        y0 = y1;
    }
    for (int i = 0; i < s->dot_count; i++)
        if (s->dots[i].x > (float)from - 20 && s->dots[i].x < (float)to + 20)
            draw_dot(s, &s->dots[i]);

    lv_draw_buf_flush_cache(buf, NULL);
    lv_area_t area;
    lv_obj_get_coords(canvas, &area);
    area.x2 = area.x1 + to - 1;
    area.x1 += from;
    lv_obj_invalidate_area(canvas, &area);
}
