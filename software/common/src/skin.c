#include "skin.h"

#include "fonts.h"

#include "lvgl_private.h"   /* lv_theme_t の中身（テーマを重ねるため） */

static struct {
    lv_style_t screen;
    lv_style_t card;            /* 箱（パネル） */
    lv_style_t matrix;          /* ボタンの並びの枠 */
    lv_style_t item;            /* 並びの中のボタン、タッチキー */
    lv_style_t item_checked;    /* 選んでいるボタン */
    lv_style_t button;          /* 押すと動くボタン */
    lv_style_t track;           /* スライダーとバーの溝 */
    lv_style_t indicator;       /* スライダーの、値のところ */
    lv_style_t knob;
    lv_style_t chart;
} st;

static lv_style_t *const all[] = {
    &st.screen, &st.card, &st.matrix, &st.item, &st.item_checked,
    &st.button, &st.track, &st.indicator, &st.knob, &st.chart,
};
#define STYLES (sizeof all / sizeof all[0])

static lv_theme_t theme;
static lv_display_t *disp;
static bool active;      /* スキン（Steam、Sport、Cyber、Term）を出しているか */
/* 既定のテーマの角の丸み（ボタン、板）。角を変えないスキンは、この値をそのまま設定する */
static int32_t theme_radius_button, theme_radius_card;

/* 面：上（top）から下（bottom）へ変わる地、縁、字。glow は縁の外の光（縁の色。0 なら光らない） */
typedef struct {
    uint32_t top, bottom, border, text;
    int32_t glow;
} face_t;

typedef struct {
    skin_colors_t c;        /* 外でも使う色 */
    uint32_t border;        /* 板の縁 */
    face_t item;            /* 並びの中のボタン、タッチキー */
    face_t selected;        /* 選んでいるボタン */
    face_t button;          /* 押すと動くボタン */
    face_t knob;
    uint32_t indicator;     /* スライダーの、値のところ */
    int32_t radius;         /* 角の丸み。-1 なら既定のテーマのまま */
    bool pixel_font;        /* 字をドットのフォントにする（fonts.h） */
} skin_t;

static const skin_t steam = {
    .c = { .ground = 0x17100A, .text = 0xF1DFB4, .panel = 0x2B1E13, .chip = 0x4A3520, .accent = 0xD9B155, .badge = 0xD9B155,
           .list_top = 0x5C4226, .list_bottom = 0x38260F, .list_sel_top = 0xB8892E, .list_sel_bottom = 0x8A6420,
           .list_border = 0x8A6A2F, .focus = 0xE8C46A },         /* 字は生成り。選んでいる行は磨いた真鍮の縁 */
    .border = 0x8A6A2F,                                     /* 暗い真鍮 */
    .item = { 0x5C4226, 0x38260F, 0x8A6A2F, 0xF1DFB4, 0 },     /* 古びた青銅 */
    .selected = { 0xE8C46A, 0xA87E2C, 0xF6E0A0, 0x21160B, 0 }, /* 磨いた真鍮 */
    .button = { 0xC0714A, 0x7A3C1E, 0xE0A57C, 0xFFF3DC, 0 },   /* 銅 */
    .knob = { 0xF0D080, 0xA87E2C, 0x5C4226, 0x21160B, 0 },
    .indicator = 0xD9B155,
    .radius = -1,
};

static const skin_t sport = {
    .c = { .ground = 0x09090A, .text = 0xF5F5F7, .panel = 0x141416, .chip = 0x2A2A2E, .accent = 0xFF2D37, .badge = 0xF2F2F4,
           .list_top = 0x2C2C30, .list_bottom = 0x17171A, .list_sel_top = 0xD8222C, .list_sel_bottom = 0x9A1019,
           .list_border = 0x4A4A50, .focus = 0xFFFFFF },         /* 選んでいる行は白（アルミ）の縁 */
    .border = 0x3A3A40,
    .item = { 0x2C2C30, 0x121214, 0x4A4A50, 0xF5F5F7, 0 },     /* ピアノブラック */
    .selected = { 0xFFFFFF, 0xC4C4CA, 0xFFFFFF, 0x0A0A0B, 0 }, /* 白（アルミ） */
    .button = { 0xE8262F, 0x9A1019, 0xFF6A70, 0xFFFFFF, 0 },   /* 赤（エンジンスタートのボタン） */
    .knob = { 0xFFFFFF, 0xC4C4CA, 0x2C2C30, 0x0A0A0B, 0 },
    .indicator = 0xE8262F,
    .radius = -1,
};

/* Cyber：サイバーパンクのコンソール風。黒に近い紺の地、ネオンの水色の縁と字、押すと動くボタンは桃色。
 * 地は暗いまま、縁と字をネオンで光らせる（塗りつぶすと強すぎるため）。角はほとんど丸めない。
 * 選んでいるものと、押すと動くボタンだけ、縁の外に光をにじませる
 * （影を描くのは重いので、数の多いタッチキーには付けない） */
static const skin_t cyber = {
    .c = { .ground = 0x04050B, .text = 0xB8FBFF, .panel = 0x080D1A, .chip = 0x142038, .accent = 0x00F0FF, .badge = 0xFF2BD6,
           .list_top = 0x0C1528, .list_bottom = 0x060A14, .list_sel_top = 0x5A0A50, .list_sel_bottom = 0x2E0529,
           .list_border = 0x1B8CA6, .focus = 0x00F0FF,                            /* 字は薄い水色（端末の字） */
           .press = 0x00F0FF, .press_opa = 100 },                                /* 押すと水色に光る */
    .border = 0x127A92,                                             /* 暗いネオン */
    .item = { 0x0C1528, 0x060A14, 0x1B8CA6, 0x9AF6FF, 0 },          /* 黒いキーに水色の縁 */
    .selected = { 0x00566A, 0x00303D, 0x00F0FF, 0xE8FFFF, 14 },     /* 暗い水色の地に、光る縁 */
    .button = { 0x5A0A50, 0x2E0529, 0xFF2BD6, 0xFFC4F4, 14 },       /* 暗い桃色の地に、光る縁 */
    .knob = { 0xFFFFFF, 0xA8FFFF, 0x00F0FF, 0x02040A, 10 },
    .indicator = 0x00F0FF,
    .radius = 3,
};

/* Term：古い CRT 端末の画面風。黒に近い緑がかった地に、ミント色の蛍光体の細い枠と字。選んでいるものは
 * ミント色で塗りつぶし、字を黒くする。押すと動くボタンはアンバーの枠と字（警告の色）。角は丸めない。
 * 選んでいるものと、押すと動くボタンだけ、縁の外に蛍光体の光をにじませる
 * （影を描くのは重いので、数の多いタッチキーには付けない） */
static const skin_t term = {
    .c = { .ground = 0x030605, .text = 0x9AF2DC, .panel = 0x06100D, .chip = 0x10302A, .accent = 0xFF9A3C, .badge = 0xFF9A3C,
           .list_top = 0x06100D, .list_bottom = 0x06100D, .list_sel_top = 0x9AF2DC, .list_sel_bottom = 0x86E4CC,
           .list_border = 0x5FD6BE, .press = 0x9AF2DC, .press_opa = 110,         /* 押すとミント色に光る */
           .heading = 0xFF9A3C,                                                  /* 見出しはアンバー */
           .focus = 0x9AF2DC },                                                  /* 字はミント色の蛍光体 */
    .border = 0x3FA896,                                             /* 暗いミント */
    .item = { 0x06100D, 0x06100D, 0x5FD6BE, 0x9AF2DC, 0 },          /* 黒い地に、細いミントの枠 */
    .selected = { 0x9AF2DC, 0x86E4CC, 0xC8FFF2, 0x062019, 12 },     /* ミントで塗りつぶし、字は黒 */
    .button = { 0x140B03, 0x140B03, 0xFF9A3C, 0xFFB566, 10 },       /* アンバーの枠と字 */
    .knob = { 0xC8FFF2, 0x9AF2DC, 0x9AF2DC, 0x062019, 10 },
    .indicator = 0x5FD6BE,
    .radius = 0,
    .pixel_font = true,
};

static const skin_t *skin_of(look_t look)
{
    return look == LOOK_STEAM ? &steam : look == LOOK_SPORT ? &sport : look == LOOK_CYBER ? &cyber
         : look == LOOK_TERM ? &term : NULL;
}

const skin_colors_t *skin_colors(look_t look)
{
    const skin_t *k = skin_of(look);
    return k ? &k->c : NULL;
}

static void face(lv_style_t *s, const face_t *f, int32_t radius)
{
    lv_style_set_radius(s, radius);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_bg_color(s, lv_color_hex(f->top));
    lv_style_set_bg_grad_color(s, lv_color_hex(f->bottom));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_VER);
    lv_style_set_border_color(s, lv_color_hex(f->border));
    lv_style_set_border_width(s, 2);
    lv_style_set_border_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, lv_color_hex(f->text));
    lv_style_set_shadow_width(s, f->glow);
    lv_style_set_shadow_spread(s, 0);
    lv_style_set_shadow_offset_x(s, 0);
    lv_style_set_shadow_offset_y(s, 0);
    lv_style_set_shadow_color(s, lv_color_hex(f->border));
    lv_style_set_shadow_opa(s, LV_OPA_70);
}

/* スタイルの中身を、スキンの色にする。どのスキンでも同じ項目を設定する（skin.h） */
static void fill(const skin_t *k)
{
    for (size_t i = 0; i < STYLES; i++)
        lv_style_reset(all[i]);
    const int32_t r_button = k->radius >= 0 ? k->radius : theme_radius_button;
    const int32_t r_card = k->radius >= 0 ? k->radius : theme_radius_card;

    lv_style_set_bg_color(&st.screen, lv_color_hex(k->c.ground));
    lv_style_set_text_color(&st.screen, lv_color_hex(k->c.text));
    lv_style_set_text_font(&st.screen, &ui_font_20);       /* 字を付けていない部品も、入れ替えられる字に */

    /* 板：背景がうっすら透ける */
    lv_style_set_bg_color(&st.card, lv_color_hex(k->c.panel));
    lv_style_set_bg_opa(&st.card, 215);
    lv_style_set_border_color(&st.card, lv_color_hex(k->border));
    lv_style_set_border_width(&st.card, 2);
    lv_style_set_radius(&st.card, r_card);
    lv_style_set_text_color(&st.card, lv_color_hex(k->c.text));

    /* ボタンの並びの枠は見せない（ボタンの間から背景が見える） */
    lv_style_set_bg_opa(&st.matrix, LV_OPA_TRANSP);
    lv_style_set_border_width(&st.matrix, 0);
    lv_style_set_text_color(&st.matrix, lv_color_hex(k->c.text));

    face(&st.item, &k->item, r_button);
    face(&st.item_checked, &k->selected, r_button);
    face(&st.button, &k->button, r_button);

    lv_style_set_bg_color(&st.track, lv_color_hex(k->c.chip));
    lv_style_set_bg_opa(&st.track, LV_OPA_COVER);
    lv_style_set_bg_color(&st.indicator, lv_color_hex(k->indicator));
    face(&st.knob, &k->knob, k->radius == 0 ? 0 : LV_RADIUS_CIRCLE);   /* 角のないスキンは、つまみも四角 */

    lv_style_set_bg_color(&st.chart, lv_color_hex(k->c.ground));
    lv_style_set_bg_opa(&st.chart, 215);
    lv_style_set_border_color(&st.chart, lv_color_hex(k->border));
    lv_style_set_border_width(&st.chart, 2);
    lv_style_set_radius(&st.chart, r_card);
    lv_style_set_line_color(&st.chart, lv_color_hex(k->c.chip));
}

/* 部品の種類ごとに、足すスタイルと付ける所 */
typedef struct {
    const lv_style_t *style;
    lv_style_selector_t sel;
} use_t;

static int uses_of(const lv_obj_t *obj, use_t *u)
{
    int n = 0;
    if (lv_obj_get_parent(obj) == NULL) {
        u[n++] = (use_t){ &st.screen, 0 };
    } else if (lv_obj_check_type(obj, &lv_obj_class)) {
        u[n++] = (use_t){ &st.card, 0 };
    } else if (lv_obj_check_type(obj, &lv_buttonmatrix_class)) {
        u[n++] = (use_t){ &st.matrix, 0 };
        u[n++] = (use_t){ &st.item, LV_PART_ITEMS };
        u[n++] = (use_t){ &st.item_checked, LV_PART_ITEMS | LV_STATE_CHECKED };
    } else if (lv_obj_check_type(obj, &lv_button_class)) {
        u[n++] = (use_t){ &st.button, 0 };
    } else if (lv_obj_check_type(obj, &lv_slider_class)) {
        u[n++] = (use_t){ &st.track, 0 };
        u[n++] = (use_t){ &st.indicator, LV_PART_INDICATOR };
        u[n++] = (use_t){ &st.knob, LV_PART_KNOB };
    } else if (lv_obj_check_type(obj, &lv_bar_class)) {
        u[n++] = (use_t){ &st.track, 0 };
    } else if (lv_obj_check_type(obj, &lv_chart_class)) {
        u[n++] = (use_t){ &st.chart, 0 };
    }
    return n;
}
#define USES_MAX 3

/* 部品が作られた：スタイルを足す。スキンでなければ、足したうえで効かないようにしておく */
static void apply_cb(lv_theme_t *th, lv_obj_t *obj)
{
    (void)th;
    use_t u[USES_MAX];
    int n = uses_of(obj, u);
    for (int i = 0; i < n; i++) {
        lv_obj_add_style(obj, u[i].style, u[i].sel);
        if (!active)
            lv_obj_set_style_enabled(obj, u[i].style, u[i].sel, false);
    }
}

static lv_obj_tree_walk_res_t switch_cb(lv_obj_t *obj, void *user)
{
    (void)user;
    use_t u[USES_MAX];
    int n = uses_of(obj, u);
    for (int i = 0; i < n; i++) {
        /* スタイルを外した部品（lv_obj_remove_style_all。枠なしの箱など）は飛ばす（LVGL が警告を出すため） */
        for (uint32_t k = 0; k < obj->style_cnt; k++) {
            if (obj->styles[k].style == u[i].style && obj->styles[k].selector == u[i].sel) {
                lv_obj_set_style_enabled(obj, u[i].style, u[i].sel, active);
                break;
            }
        }
    }
    return LV_OBJ_TREE_WALK_NEXT;
}

void skin_init(lv_display_t *d)
{
    if (disp)
        return;
    disp = d;
    fonts_init();
    /* 既定のテーマの角の丸みを、試しに作った部品から読む（スキンを重ねる前に） */
    lv_obj_t *probe_card = lv_obj_create(lv_display_get_screen_active(d));
    lv_obj_t *probe_button = lv_button_create(probe_card);
    theme_radius_card = lv_obj_get_style_radius(probe_card, 0);
    theme_radius_button = lv_obj_get_style_radius(probe_button, 0);
    lv_obj_delete(probe_card);
    for (size_t i = 0; i < STYLES; i++)
        lv_style_init(all[i]);
    fill(&steam);
    lv_theme_t *base = lv_display_get_theme(d);
    theme = *base;
    lv_theme_set_parent(&theme, base);
    lv_theme_set_apply_cb(&theme, apply_cb);
    lv_display_set_theme(d, &theme);
    /* 画面はもう作ってあるので、直に足す */
    apply_cb(&theme, lv_display_get_screen_active(d));
}

void skin_set(look_t look)
{
    if (!disp)
        return;
    const skin_t *k = skin_of(look);
    active = k != NULL;
    if (k)
        fill(k);
    fonts_set_pixel(k && k->pixel_font);
    /* 作ってある部品を、すべて切り替える（画面と、その上に重ねる層） */
    lv_obj_t *const roots[] = {
        lv_display_get_screen_active(disp), lv_display_get_layer_top(disp), lv_display_get_layer_sys(disp),
    };
    for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++) {
        lv_obj_tree_walk(roots[i], switch_cb, NULL);
        lv_obj_invalidate(roots[i]);
    }
}
