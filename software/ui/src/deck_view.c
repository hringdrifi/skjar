#include "deck_view.h"

#include <string.h>

#include "deck_model.h"
#include "fonts.h"
#include "skin.h"

#include "lvgl_private.h"   /* lv_image_cache_drop */

#define STRIP_H 80      /* 上の帯。Keys タブの Widget strip と同じ高さ */
#define GAP     10      /* ボタンの間。Keys タブのキーと同じ */
#define STRIP_BUTTON_W 150
#define STRIP_BUTTON_H 64

typedef struct {
    lv_obj_t *tile;
    lv_obj_t *image;
    lv_obj_t *label;
    lv_obj_t *veil;             /* 上に重ねる色：押している間と、使えない間 */
    lv_image_dsc_t dsc;
    deck_blob_t *shown;         /* image に出しているもの */
    bool touched;               /* 指が載っているか、押している（見た目） */
    bool armed;                 /* 指が載ったとき、使える状態だった */
} tile_t;

static tile_t tiles[DECK_KEYS_MAX];
static int panel_w, panel_h, cols, rows, keys;
static look_t look;
static const skin_colors_t *skin;
static deck_hooks_t hooks;
static lv_obj_t *panel, *btn_prev, *btn_next, *lbl_page, *lbl_state, *btn_sync, *lbl_sync, *message;
static bool usable;

/* ---- 割り付け ---- */

/* 初めの 12 列 × 2 段なら、Keys タブのキーと同じ位置と大きさ（ピッチ 160 px、ボタン 150 px）になる */
static int pitch_x(int w, int c) { return w / c; }
static int pitch_y(int h, int r) { return (h - STRIP_H) / r; }

/* Companion の画像は正方形なので、ボタンもいつも正方形にする（横長にすると、左右に地の色の帯が残る） */
int deck_view_image_px(int w, int h, int c, int r)
{
    int x = pitch_x(w, c) - GAP, y = pitch_y(h, r) - GAP;
    return x < y ? x : y;
}

static uint32_t text_colour(void)
{
    return skin ? skin->text : 0xE8E8EA;
}

/* ---- ボタン ---- */

static void update_veil(tile_t *t)
{
    bool light = skin && skin->press_opa > 0;
    if (!usable) {
        lv_obj_set_style_bg_color(t->veil, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(t->veil, 150, 0);
    } else if (t->touched) {
        lv_obj_set_style_bg_color(t->veil, light ? lv_color_hex(skin->press) : lv_color_white(), 0);
        lv_obj_set_style_bg_opa(t->veil, light ? skin->press_opa : 70, 0);
    }
    lv_obj_set_hidden(t->veil, usable && !t->touched);
}

static void press(int key, bool down)
{
    tile_t *t = &tiles[key];
    if (down) {
        t->touched = deck_model_press(key, true);
    } else {
        deck_model_press(key, false);
        t->touched = false;
    }
    update_veil(t);
}

int deck_view_key_at(int x, int y)
{
    lv_area_t a;
    lv_obj_get_coords(panel, &a);
    x -= a.x1;
    y -= a.y1 + STRIP_H;
    if (x < 0 || y < 0)
        return -1;
    int col = x / pitch_x(panel_w, cols), row = y / pitch_y(panel_h, rows);
    return col < cols && row < rows ? row * cols + col : -1;
}

void deck_view_touch(int key, bool on)
{
    if (key < 0 || key >= keys)
        return;
    tile_t *t = &tiles[key];
    if (on)
        t->armed = usable;
    t->touched = on && usable;
    update_veil(t);
}

/* つながる前に載せた指を、つながったあとに離しても押さない（armed） */
void deck_view_press(int key, bool down)
{
    if (key < 0 || key >= keys || (down && !tiles[key].armed))
        return;
    press(key, down);
    if (!down)
        tiles[key].armed = false;
}

void deck_view_release(void)
{
    for (int i = 0; i < keys; i++)
        if (tiles[i].touched)
            press(i, false);
}

static bool ascii(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s >= 0x80)
            return false;
    return true;
}

void deck_view_button(int key)
{
    const deck_button_t *b = deck_model_button(key);
    tile_t *t = &tiles[key];
    bool empty = !b->has_image && !b->text[0] && b->bg == 0;

    if (t->shown != b->blob) {
        /* LVGL は展開した画像を dsc のアドレスで覚えているので、中身を替える前に忘れさせる */
        lv_image_set_src(t->image, NULL);
        lv_image_cache_drop(&t->dsc);
        t->shown = b->blob;
        memset(&t->dsc, 0, sizeof t->dsc);
        if (b->blob) {
            t->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
            t->dsc.header.cf = LV_COLOR_FORMAT_RAW;
            t->dsc.data = b->blob->data;
            t->dsc.data_size = (uint32_t)b->blob->len;
            lv_image_set_src(t->image, &t->dsc);
        }
        lv_obj_set_hidden(t->image, !b->blob);
    }

    /* 何もないボタンは、板の色で控えめに見せる */
    lv_obj_set_style_bg_color(t->tile, lv_color_hex(!empty ? b->bg : skin ? skin->panel : 0x1C1D20), 0);
    lv_obj_set_style_bg_opa(t->tile, empty ? LV_OPA_50 : LV_OPA_COVER, 0);
    /* Companion が押されているとみなしているものは、縁を明るくする */
    lv_obj_set_style_border_color(t->tile, lv_color_hex(b->pressed ? skin ? skin->focus : 0xFFFFFF
                                                                   : skin ? skin->list_border : 0x3A3C42), 0);
    lv_obj_set_style_border_opa(t->tile, b->pressed ? LV_OPA_COVER : empty ? LV_OPA_40 : LV_OPA_70, 0);

    bool words = b->text[0] && !b->blob;
    if (words) {
        lv_obj_set_style_text_color(t->label, lv_color_hex(b->fg), 0);
        const lv_font_t *font = ascii(b->text) ? NULL : hooks.font();
        lv_obj_set_style_text_font(t->label, font ? font : &ui_font_20, 0);
        lv_label_set_text(t->label, b->text);
    }
    lv_obj_set_hidden(t->label, !words);
}

static void create_tile(int key)
{
    tile_t *t = &tiles[key];
    int px = pitch_x(panel_w, cols), py = pitch_y(panel_h, rows);
    int size = deck_view_image_px(panel_w, panel_h, cols, rows);

    t->tile = lv_obj_create(panel);
    lv_obj_remove_style_all(t->tile);
    lv_obj_set_size(t->tile, size, size);
    lv_obj_set_pos(t->tile, key % cols * px + (px - size) / 2, STRIP_H + key / cols * py + (py - size) / 2);
    lv_obj_set_style_border_width(t->tile, 2, 0);
    lv_obj_set_style_border_post(t->tile, true, 0);
    lv_obj_set_scrollable(t->tile, false);
    lv_obj_set_clickable(t->tile, false);       /* 指は ui.c の deck_input が読む */

    t->image = lv_image_create(t->tile);
    lv_obj_center(t->image);

    t->label = lv_label_create(t->tile);
    lv_obj_set_width(t->label, size - 12);
    lv_obj_set_style_max_height(t->label, size - 8, 0);
    lv_obj_set_style_text_align(t->label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(t->label, "");
    lv_obj_center(t->label);

    t->veil = lv_obj_create(t->tile);
    lv_obj_remove_style_all(t->veil);
    lv_obj_set_size(t->veil, size, size);
    lv_obj_center(t->veil);
    lv_obj_set_clickable(t->veil, false);
    lv_obj_set_scrollable(t->veil, false);
    update_veil(t);
}

/* ---- 上の帯 ---- */

static void on_prev(lv_event_t *e)
{
    (void)e;
    deck_model_change_page(false);
}

static void on_next(lv_event_t *e)
{
    (void)e;
    deck_model_change_page(true);
}

static void on_sync(lv_event_t *e)
{
    (void)e;
    deck_model_sync_all();
}

void deck_view_status(void)
{
    const deck_status_t *s = deck_model_status();
    bool ready = s->link == DECK_READY;

    if (usable != ready) {
        usable = ready;
        for (int i = 0; i < keys; i++) {
            tiles[i].touched = tiles[i].armed = false;
            update_veil(&tiles[i]);
        }
    }

    if (s->page > 0)
        lv_label_set_text_fmt(lbl_page, "Page %d", s->page);
    else
        lv_label_set_text(lbl_page, "Page -");
    lv_obj_set_state(btn_prev, LV_STATE_DISABLED, !ready || !s->can_change_page);
    lv_obj_set_state(btn_next, LV_STATE_DISABLED, !ready || !s->can_change_page);

    lv_label_set_text(lbl_state, s->link == DECK_NO_BRIDGE      ? "PC: offline"
                                 : s->link == DECK_NO_COMPANION ? "No Companion"
                                 : s->link == DECK_PENDING      ? "Approval"
                                 : s->wifi                      ? LV_SYMBOL_WIFI " Wi-Fi"
                                                                : LV_SYMBOL_USB " USB");

    if (s->waiting > 0)
        lv_label_set_text_fmt(lbl_sync, LV_SYMBOL_DOWNLOAD " %d", s->waiting);
    else if (s->sync_total > 0)
        lv_label_set_text_fmt(lbl_sync, LV_SYMBOL_REFRESH " %d/%d", s->sync_done, s->sync_total);
    else
        lv_label_set_text(lbl_sync, LV_SYMBOL_REFRESH " Sync");
    lv_obj_set_state(btn_sync, LV_STATE_DISABLED, !ready);

    const char *text = s->link == DECK_NO_BRIDGE      ? "Waiting for the deck bridge on the PC"
                       : s->link == DECK_NO_COMPANION ? "Waiting for Companion on the PC"
                       : s->link == DECK_PENDING      ? "Approve this SKJAR in Companion"
                                                      : NULL;
    if (text)
        lv_label_set_text(message, text);
    lv_obj_set_hidden(message, !text);
}

void deck_view_set_look(look_t selected)
{
    look = selected;
    skin = skin_colors(look);
    int radius = look == LOOK_TERM ? 0 : look == LOOK_CYBER ? 3 : 8;
    for (int i = 0; i < keys; i++) {
        lv_obj_set_style_radius(tiles[i].tile, radius, 0);
        lv_obj_set_style_radius(tiles[i].veil, radius, 0);
        lv_obj_set_style_radius(tiles[i].image, radius, 0);     /* 画像の角も、縁に合わせて丸く切る */
        deck_view_button(i);
        update_veil(&tiles[i]);
    }
    lv_color_t text = lv_color_hex(text_colour());
    lv_obj_set_style_text_color(lbl_page, skin && skin->heading ? lv_color_hex(skin->heading) : text, 0);
    lv_obj_set_style_text_color(lbl_state, text, 0);
    lv_obj_set_style_text_color(lbl_sync, text, 0);
    lv_obj_set_style_bg_color(btn_sync, lv_color_hex(skin ? skin->chip : 0x3A3C42), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(message, text, 0);
    lv_obj_set_style_bg_color(message, lv_color_hex(skin ? skin->ground : 0x101114), 0);
    lv_obj_set_style_radius(message, radius, 0);
}

static lv_obj_t *strip_label(lv_obj_t *strip, const lv_font_t *font, int x, int w, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(strip);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, "");
    lv_obj_align(l, LV_ALIGN_LEFT_MID, x, 0);
    return l;
}

static lv_obj_t *strip_button(lv_obj_t *strip, const char *label, lv_event_cb_t clicked, int x)
{
    lv_obj_t *b = hooks.button(strip, label, clicked);
    lv_obj_set_size(b, STRIP_BUTTON_W, STRIP_BUTTON_H);
    lv_obj_align(b, LV_ALIGN_LEFT_MID, x, 0);
    return b;
}

lv_obj_t *deck_view_create(lv_obj_t *parent, int w, int h, int c, int r, const deck_hooks_t *h_)
{
    panel_w = w;
    panel_h = h;
    cols = c;
    rows = r;
    keys = c * r;
    hooks = *h_;

    panel = lv_obj_create(parent);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, w, h);
    lv_obj_set_scrollable(panel, false);
    for (int i = 0; i < keys; i++)
        create_tile(i);

    /* 上の帯：左につながり方、中央にページの切り替え、右に同期 */
    lv_obj_t *strip = lv_obj_create(panel);
    lv_obj_remove_style_all(strip);
    lv_obj_set_size(strip, w, STRIP_H);
    lv_obj_set_scrollable(strip, false);
    lbl_state = strip_label(strip, &ui_font_20, 24, 400, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_text_opa(lbl_state, LV_OPA_70, 0);
    int middle = w / 2;
    btn_prev = strip_button(strip, LV_SYMBOL_LEFT, on_prev, middle - 80 - GAP / 2 - STRIP_BUTTON_W);
    lbl_page = strip_label(strip, &ui_font_28, middle - 80, 160, LV_TEXT_ALIGN_CENTER);
    btn_next = strip_button(strip, LV_SYMBOL_RIGHT, on_next, middle + 80 + GAP / 2);
    /* 全ページの同期：いつもは要らないので、地のない控えめなボタンにする */
    btn_sync = lv_obj_create(strip);
    lv_obj_remove_style_all(btn_sync);
    lv_obj_set_size(btn_sync, STRIP_BUTTON_W, STRIP_BUTTON_H);
    lv_obj_align(btn_sync, LV_ALIGN_RIGHT_MID, -GAP / 2, 0);
    lv_obj_set_scrollable(btn_sync, false);
    lv_obj_set_clickable(btn_sync, true);
    lv_obj_set_style_radius(btn_sync, 8, 0);
    lv_obj_set_style_bg_opa(btn_sync, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_text_opa(btn_sync, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_add_event_cb(btn_sync, on_sync, LV_EVENT_CLICKED, NULL);
    lbl_sync = lv_label_create(btn_sync);
    lv_obj_set_style_text_font(lbl_sync, &ui_font_20, 0);
    lv_obj_center(lbl_sync);

    message = lv_label_create(panel);
    lv_obj_set_style_text_font(message, &ui_font_28, 0);
    lv_obj_set_style_bg_opa(message, LV_OPA_90, 0);
    lv_obj_set_style_pad_hor(message, 36, 0);
    lv_obj_set_style_pad_ver(message, 20, 0);
    lv_obj_align(message, LV_ALIGN_CENTER, 0, STRIP_H / 2);

    deck_view_set_look(LOOK_PLAIN);     /* あとで ui.c が、いまの見た目を知らせる */
    deck_view_status();
    return panel;
}
