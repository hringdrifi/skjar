#include "skin.h"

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
static bool active;      /* スキン（Steam、Sport）を出しているか */

/* 面：上（top）から下（bottom）へ変わる地、縁、字 */
typedef struct {
    uint32_t top, bottom, border, text;
} face_t;

typedef struct {
    skin_colors_t c;        /* 外でも使う色 */
    uint32_t text;
    uint32_t border;        /* 板の縁 */
    face_t item;            /* 並びの中のボタン、タッチキー */
    face_t selected;        /* 選んでいるボタン */
    face_t button;          /* 押すと動くボタン */
    face_t knob;
    uint32_t indicator;     /* スライダーの、値のところ */
} skin_t;

static const skin_t steam = {
    .c = { .ground = 0x17100A, .panel = 0x2B1E13, .chip = 0x4A3520, .accent = 0xD9B155, .badge = 0xD9B155,
           .list_top = 0x5C4226, .list_bottom = 0x38260F, .list_sel_top = 0xB8892E, .list_sel_bottom = 0x8A6420,
           .list_border = 0x8A6A2F },
    .text = 0xF1DFB4,                                       /* 生成り */
    .border = 0x8A6A2F,                                     /* 暗い真鍮 */
    .item = { 0x5C4226, 0x38260F, 0x8A6A2F, 0xF1DFB4 },     /* 古びた青銅 */
    .selected = { 0xE8C46A, 0xA87E2C, 0xF6E0A0, 0x21160B }, /* 磨いた真鍮 */
    .button = { 0xC0714A, 0x7A3C1E, 0xE0A57C, 0xFFF3DC },   /* 銅 */
    .knob = { 0xF0D080, 0xA87E2C, 0x5C4226, 0x21160B },
    .indicator = 0xD9B155,
};

static const skin_t sport = {
    .c = { .ground = 0x09090A, .panel = 0x141416, .chip = 0x2A2A2E, .accent = 0xFF2D37, .badge = 0xF2F2F4,
           .list_top = 0x2C2C30, .list_bottom = 0x17171A, .list_sel_top = 0xD8222C, .list_sel_bottom = 0x9A1019,
           .list_border = 0x4A4A50 },
    .text = 0xF5F5F7,
    .border = 0x3A3A40,
    .item = { 0x2C2C30, 0x121214, 0x4A4A50, 0xF5F5F7 },     /* ピアノブラック */
    .selected = { 0xFFFFFF, 0xC4C4CA, 0xFFFFFF, 0x0A0A0B }, /* 白（アルミ） */
    .button = { 0xE8262F, 0x9A1019, 0xFF6A70, 0xFFFFFF },   /* 赤（エンジンスタートのボタン） */
    .knob = { 0xFFFFFF, 0xC4C4CA, 0x2C2C30, 0x0A0A0B },
    .indicator = 0xE8262F,
};

static const skin_t *skin_of(look_t look)
{
    return look == LOOK_STEAM ? &steam : look == LOOK_SPORT ? &sport : NULL;
}

const skin_colors_t *skin_colors(look_t look)
{
    const skin_t *k = skin_of(look);
    return k ? &k->c : NULL;
}

static void face(lv_style_t *s, const face_t *f)
{
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_bg_color(s, lv_color_hex(f->top));
    lv_style_set_bg_grad_color(s, lv_color_hex(f->bottom));
    lv_style_set_bg_grad_dir(s, LV_GRAD_DIR_VER);
    lv_style_set_border_color(s, lv_color_hex(f->border));
    lv_style_set_border_width(s, 2);
    lv_style_set_border_opa(s, LV_OPA_COVER);
    lv_style_set_text_color(s, lv_color_hex(f->text));
    lv_style_set_shadow_width(s, 0);
}

/* スタイルの中身を、スキンの色にする。どのスキンでも同じ項目を設定する（skin.h） */
static void fill(const skin_t *k)
{
    for (size_t i = 0; i < STYLES; i++)
        lv_style_reset(all[i]);

    lv_style_set_bg_color(&st.screen, lv_color_hex(k->c.ground));
    lv_style_set_text_color(&st.screen, lv_color_hex(k->text));

    /* 板：背景がうっすら透ける */
    lv_style_set_bg_color(&st.card, lv_color_hex(k->c.panel));
    lv_style_set_bg_opa(&st.card, 215);
    lv_style_set_border_color(&st.card, lv_color_hex(k->border));
    lv_style_set_border_width(&st.card, 2);
    lv_style_set_text_color(&st.card, lv_color_hex(k->text));

    /* ボタンの並びの枠は見せない（ボタンの間から背景が見える） */
    lv_style_set_bg_opa(&st.matrix, LV_OPA_TRANSP);
    lv_style_set_border_width(&st.matrix, 0);
    lv_style_set_text_color(&st.matrix, lv_color_hex(k->text));

    face(&st.item, &k->item);
    face(&st.item_checked, &k->selected);
    face(&st.button, &k->button);

    lv_style_set_bg_color(&st.track, lv_color_hex(k->c.chip));
    lv_style_set_bg_opa(&st.track, LV_OPA_COVER);
    lv_style_set_bg_color(&st.indicator, lv_color_hex(k->indicator));
    face(&st.knob, &k->knob);

    lv_style_set_bg_color(&st.chart, lv_color_hex(k->c.ground));
    lv_style_set_bg_opa(&st.chart, 215);
    lv_style_set_border_color(&st.chart, lv_color_hex(k->border));
    lv_style_set_border_width(&st.chart, 2);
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
    /* 作ってある部品を、すべて切り替える（画面と、その上に重ねる層） */
    lv_obj_t *const roots[] = {
        lv_display_get_screen_active(disp), lv_display_get_layer_top(disp), lv_display_get_layer_sys(disp),
    };
    for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++) {
        lv_obj_tree_walk(roots[i], switch_cb, NULL);
        lv_obj_invalidate(roots[i]);
    }
}
