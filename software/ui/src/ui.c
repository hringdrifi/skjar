/*
 * タッチ UI の画面（試作）。1920 × 480 を、ヘッダー（80 px）と下の面（400 px）に分ける。
 *
 * ヘッダー：時計、タブのボタン（Keys / Pad / Media / Apps / System）、状態の札（レイヤー、物理キーの出力先、
 *           電源、CPU と温度。RP2040 とつながっていないときだけ赤い札）
 * 下の面（物理キーに近い側）：開いているタブの中身
 *   Keys   2 段 × 12 キーのタッチキーを一番下に寄せる。物理キーの代わりに使う。割り当ては RMK のキーマップ
 *          （7〜10 行目）で、レイヤーで変わり、Vial で変えられる。押した・離したを番号で RP2040 に送る
 *   Pad    トラックパッド（trackpad.c。マルチタッチは touch_source.c）、スクロールの帯、L / M / R
 *   Media  メディアキー（固定。PC に送るか、CM0 で鳴らす音楽を操作するか）と、バックライトの明るさ
 *   System 左から、コンソールと CPU のグラフとメモリ、画面（Look、Widget strip）、入力（Back on typing、
 *          Swipe to pad）、本体（Wi-Fi、技適の表示とライセンス、RP2040 の UF2、電源を切る）
 *   Apps   コンソールから起動するアプリ（software/apps/）のタイル。叩くと、UI を手放してそのアプリを動かし、
 *          終わると UI に戻る（一覧は applist.c、起動は main.c）
 *
 * タブは、上のボタンのほかに、Vial の USER0〜4 キー（Keys / Pad / Media / Apps / System）でも開ける。
 * 文字や機能のキーを押すと、設定によって Keys タブに戻る（settings.h）。
 *
 * キーの大きさ：表示領域は 219.88 mm（TOUCH-A の図面）で 1920 px、1 px = 0.1145 mm。12 キーを
 * 19.05 mm（166 px）で並べると収まらないので、160 px（18.32 mm）で均等に並べる。真ん中は物理キーの
 * 列と合い、外側ほどずれる（両端で約 4 mm）。
 */
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lvgl.h"

#include "about.h"
#include "background.h"
#include "backlight.h"
#include "deck.h"
#include "deck_model.h"
#include "icons.h"
#include "keylabel.h"
#include "keysound.h"
#include "link.h"
#include "movie.h"
#include "music.h"
#include "platform.h"
#include "settings.h"
#include "fonts.h"
#include "skin.h"
#include "sysinfo.h"
#include "touch_source.h"
#include "keytap.h"
#include "trackpad.h"
#include "widgets.h"

#define SCREEN_W      1920
#define TOP_H         80      /* ヘッダー */
#define TOP_PAD       24      /* ヘッダーの左右の余白 */
#define BODY_H        400     /* タブの中身 */
#define KEY_PITCH     160     /* 18.32 mm */
#define KEY_GAP       10
#define KEY_COLS      12
#define KEY_ROWS      2
#define TOUCH_KEYS    (KEY_COLS * KEY_ROWS)
#define MAX_LAYERS    8
#define CODE_LEN      24
#define LABEL_LEN     48

#define COUNT(a)      (sizeof(a) / sizeof((a)[0]))

/* ヘッダーのボタンの並び順 */
enum { TAB_KEYS, TAB_DECK, TAB_PAD, TAB_MEDIA, TAB_APPS, TAB_SYSTEM, TAB_COUNT };

static ui_actions_t actions;

/* ---- 固定のキー（Media タブ）----
 * 相手が PC のときは、HID の使用法で送る。SKJAR のときは、同じ並びのボタンで、CM0 で鳴らす音楽
 * （SD カードのフォルダの曲。music.h）を操作する */

#define PAGE_KB       0x07
#define PAGE_CONSUMER 0x0C

typedef struct {
    const char *label;
    uint8_t page;
    uint16_t usage;
} fixed_key_t;

#define C(l, u) { (l), PAGE_CONSUMER, (u) }

static const fixed_key_t keys_media[] = {
    C(LV_SYMBOL_PREV, 0xB6), C(LV_SYMBOL_PLAY " " LV_SYMBOL_PAUSE, 0xCD), C(LV_SYMBOL_STOP, 0xB7),
    C(LV_SYMBOL_NEXT, 0xB5), C(LV_SYMBOL_MUTE, 0xE2), C(LV_SYMBOL_VOLUME_MID " -", 0xEA),
    C(LV_SYMBOL_VOLUME_MAX " +", 0xE9),
};

/* keys_media の並びの順 */
enum { MEDIA_PREV, MEDIA_PLAY, MEDIA_STOP, MEDIA_NEXT, MEDIA_MUTE, MEDIA_VOL_DOWN, MEDIA_VOL_UP };

static int media_pressed = -1;
static void media_refresh(void);

/* CM0 で鳴らす音楽のボタン（押した瞬間に 1 回） */
static void music_button(uint32_t id)
{
    switch (id) {
    case MEDIA_PREV: music_prev(); break;
    case MEDIA_PLAY: music_play_pause(); break;
    case MEDIA_STOP: music_stop(); break;
    case MEDIA_NEXT: music_next(); break;
    case MEDIA_MUTE: music_mute_toggle(); break;
    case MEDIA_VOL_DOWN:
    case MEDIA_VOL_UP:
        music_volume_step(id == MEDIA_VOL_UP ? MUSIC_VOLUME_STEP : -MUSIC_VOLUME_STEP);
        settings()->music_volume = music_volume();
        settings_save();
        break;
    default: break;
    }
    media_refresh();
}

static void media_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (settings()->media_source == MEDIA_LOCAL) {
        if (code == LV_EVENT_VALUE_CHANGED)
            music_button(*(uint32_t *)lv_event_get_param(e));
        return;
    }
    if (code == LV_EVENT_VALUE_CHANGED) {
        /* CLICK_TRIG を付けていないので、押した瞬間に届く */
        uint32_t id = *(uint32_t *)lv_event_get_param(e);
        if (media_pressed >= 0)
            link_send_key(keys_media[media_pressed].page, keys_media[media_pressed].usage, false);
        media_pressed = (int)id;
        link_send_key(keys_media[id].page, keys_media[id].usage, true);
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && media_pressed >= 0) {
        link_send_key(keys_media[media_pressed].page, keys_media[media_pressed].usage, false);
        media_pressed = -1;
    }
}

/* ---- 上の帯（ヘッダー）：時計、タブのボタン、状態の札 ---- */

static lv_obj_t *lbl_time, *lbl_date, *lbl_ram;
static lv_obj_t *body;
static lv_obj_t *tab_bar;
static lv_obj_t *header_line;    /* Sport、Cyber、Term：ヘッダーの下の縁の、ライン（赤、水色、ミント色） */
static lv_obj_t *look_selector;
static lv_obj_t *return_selector, *bl_slider, *bl_note, *cpu_chart;
static lv_chart_series_t *cpu_series;

/* 状態の札：角の丸い小さな箱に、色と文字。色で状態が分かるようにする */
typedef struct {
    lv_obj_t *box;
    lv_obj_t *label;
} chip_t;

static chip_t chip_layer, chip_out, chip_pwr, chip_sys, chip_link;
static lv_obj_t *lbl_cpu, *lbl_temp;    /* CPU の札の、数字の欄 */

static look_t current_look;
/* 札の普段の色（見た目で変わる） */
#define COLOR_MUTED  lv_color_hex(skin_colors(current_look) ? skin_colors(current_look)->chip : 0x3A3F47)
#define COLOR_ACCENT lv_palette_main(LV_PALETTE_ORANGE)
#define COLOR_WARN   lv_palette_darken(LV_PALETTE_AMBER, 2)
#define COLOR_BAD    lv_palette_darken(LV_PALETTE_RED, 1)

static lv_obj_t *plain_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, "");
    return l;
}

/* ---- 見た目（Look）：Plain、Glass（背景の画像と、半透明のボタン）、Steam、Sport、Cyber、Term（skin.h） ---- */

/* 背景を出すときに半透明にするところ。普段は、テーマの色（不透明）のまま */
typedef struct {
    lv_obj_t *obj;
    lv_style_selector_t sel;
    lv_opa_t opa;
} glass_t;

static glass_t glass_list[160];
static int glass_count;

static void glass(lv_obj_t *obj, lv_style_selector_t sel, lv_opa_t opa)
{
    if (glass_count < (int)COUNT(glass_list))
        glass_list[glass_count++] = (glass_t){ obj, sel, opa };
    else
        fprintf(stderr, "ui: glass_list is full\n");
}

/* ボタンの並び（buttonmatrix）：枠は透明、ボタンは半透明、選んでいる・押しているボタンは濃いめ */
#define GLASS_ITEM_OPA 110      /* Glass のときのボタンの透け具合 */
/* 押している間の見た目。どのボタンも同じだけ、黒を重ねて暗くする（テーマの初期値は 35/255）。
 * Plain は 45。Glass は、半透明の地だけを暗くしても透けた背景の明るさが残って効きが弱いので、
 * 重ねる黒を 60 にし、押している間は透け具合も下げる（GLASS_PRESSED_OPA） */
#define PRESS_DARKEN_PLAIN    45
#define PRESS_DARKEN_GLASS  60
#define GLASS_PRESSED_OPA     180
#define GLASS_SELECTED_OPA    230   /* 選んでいるタブや選択肢（青）は濃いめにして目立たせる */

typedef struct {
    lv_obj_t *obj;
    lv_style_selector_t sel;
} press_t;

static press_t press_list[96];
static int press_count;

static void press_look(lv_obj_t *obj, lv_style_selector_t sel)
{
    lv_obj_set_style_recolor(obj, lv_color_black(), sel);
    lv_obj_set_style_recolor_opa(obj, PRESS_DARKEN_PLAIN, sel);
    if (press_count < (int)COUNT(press_list))
        press_list[press_count++] = (press_t){ obj, sel };
    else
        fprintf(stderr, "ui: press_list is full\n");
}

/* ボタンの並び（buttonmatrix）の透け具合。pressed は押している間の印の状態（普通は PRESSED。
 * タッチキーは CHECKED を「押している」の印に使う） */
static void glass_matrix_with(lv_obj_t *m, lv_state_t pressed)
{
    glass(m, LV_PART_MAIN, LV_OPA_TRANSP);
    glass(m, LV_PART_ITEMS, GLASS_ITEM_OPA);
    glass(m, LV_PART_ITEMS | pressed, GLASS_PRESSED_OPA);
    if (pressed != LV_STATE_CHECKED) {
        glass(m, LV_PART_ITEMS | LV_STATE_CHECKED, GLASS_SELECTED_OPA);
        glass(m, LV_PART_ITEMS | LV_STATE_CHECKED | LV_STATE_PRESSED, GLASS_SELECTED_OPA);
    }
}

/* 見出し（時計、Media の曲名）：スキンが差し色（skin_colors_t の heading）を持つなら、
 * その色にする。持たなければ、普段の色（字は付けた色を外す、アイコンは作ったときの色）に戻す */
typedef struct {
    lv_obj_t *obj;
    bool image;
    lv_color_t normal;      /* アイコンの、普段の色 */
} heading_t;

static heading_t heading_list[24];
static int heading_count;

static void heading(lv_obj_t *obj)
{
    if (!obj || heading_count >= (int)COUNT(heading_list))
        return;
    bool image = lv_obj_check_type(obj, &lv_image_class);
    heading_list[heading_count++] = (heading_t){ obj, image,
                                                 image ? lv_obj_get_style_image_recolor(obj, 0) : lv_color_black() };
}

static void headings_set_look(const skin_colors_t *skin)
{
    const bool tint = skin && skin->heading;
    for (int i = 0; i < heading_count; i++) {
        const heading_t *h = &heading_list[i];
        if (h->image)
            lv_obj_set_style_image_recolor(h->obj, tint ? lv_color_hex(skin->heading) : h->normal, 0);
        else if (tint)
            lv_obj_set_style_text_color(h->obj, lv_color_hex(skin->heading), 0);
        else
            lv_obj_remove_local_style_prop(h->obj, LV_STYLE_TEXT_COLOR, 0);
    }
}

static void glass_matrix(lv_obj_t *m)
{
    glass_matrix_with(m, LV_STATE_PRESSED);
}

static lv_obj_t *keys_matrix;
static lv_obj_t *pad_area, *pad_strip, *pad_btn_left, *pad_btn_middle, *pad_btn_right;
static bool pad_grab;       /* タッチキーの上から滑ってきた指が、まだ離れていない */
static bool pad_by_swipe;   /* Pad タブを、タッチキーか Deck のボタンの上のスワイプで開いた（Swipe to pad） */
static int swipe_tab;       /* そのスワイプを始めたタブ（Return で戻る先） */
static uint32_t pad_touched_ms;     /* パッドに最後に指があった時刻 */
/* Swipe to pad が Return のとき：スワイプで開いた Pad タブを、触らないままこれだけたったら Keys タブに戻す */
#define SWIPE_RETURN_MS 1500
static void show_tab(int tab, bool by_key);
static void refresh_chips(void);
/* Apps タブのタイル（タッチキーと同じ暗い色にする） */
static lv_obj_t *app_tiles[32];
static int app_tile_count;

/* タッチキーの普段の見た目（地、縁、字）を写す。押しているタッチキー（CHECKED の印）、Pad の L / M / R、
 * Apps のタイルに使う。
 * 直に付けた色はテーマやスキンより強いので、見た目が変わるたびに写し直す */
static void copy_key_look(lv_obj_t *obj, lv_style_selector_t sel)
{
    const lv_part_t k = LV_PART_ITEMS;
    lv_obj_set_style_bg_color(obj, lv_obj_get_style_bg_color(keys_matrix, k), sel);
    lv_obj_set_style_bg_grad_color(obj, lv_obj_get_style_bg_grad_color(keys_matrix, k), sel);
    lv_obj_set_style_bg_grad_dir(obj, lv_obj_get_style_bg_grad_dir(keys_matrix, k), sel);
    lv_obj_set_style_border_color(obj, lv_obj_get_style_border_color(keys_matrix, k), sel);
    lv_obj_set_style_border_width(obj, lv_obj_get_style_border_width(keys_matrix, k), sel);
    lv_obj_set_style_text_color(obj, lv_obj_get_style_text_color(keys_matrix, k), sel);
}

static lv_obj_t *deck_buttons[2];   /* Deck タブの、前のページ・次のページ */
static int deck_button_count;

static void apply_look(look_t look)
{
    bool picture = look == LOOK_GLASS;
    const skin_colors_t *skin = skin_colors(look);
    current_look = look;
    skin_set(look);
    background_show(picture ? BACKGROUND_PICTURE : look == LOOK_STEAM ? BACKGROUND_STEAM
                    : look == LOOK_SPORT ? BACKGROUND_SPORT : look == LOOK_CYBER ? BACKGROUND_CYBER
                    : look == LOOK_TERM ? BACKGROUND_TERM : BACKGROUND_NONE);
    for (int i = 0; i < glass_count; i++) {
        if (picture)
            lv_obj_set_style_bg_opa(glass_list[i].obj, glass_list[i].opa, glass_list[i].sel);
        else
            lv_obj_remove_local_style_prop(glass_list[i].obj, LV_STYLE_BG_OPA, glass_list[i].sel);
    }
    /* 押している間：黒を重ねて暗くする。地が黒に近いスキン（Cyber、Term）は、明るい色を重ねて光らせる */
    const bool press_light = skin && skin->press_opa > 0;
    for (int i = 0; i < press_count; i++) {
        lv_obj_set_style_recolor(press_list[i].obj, press_light ? lv_color_hex(skin->press) : lv_color_black(),
                                 press_list[i].sel);
        lv_obj_set_style_recolor_opa(press_list[i].obj,
                                     press_light ? skin->press_opa
                                     : picture  ? PRESS_DARKEN_GLASS : PRESS_DARKEN_PLAIN,
                                     press_list[i].sel);
    }

    /* 直に色を付けてある所を塗り直す */
    copy_key_look(keys_matrix, LV_PART_ITEMS | LV_STATE_CHECKED);
    copy_key_look(pad_btn_left, 0);
    copy_key_look(pad_btn_middle, 0);
    copy_key_look(pad_btn_right, 0);
    /* Apps のタイル：ボタンの色（青、銅、赤）が大きな面に並ぶと強すぎるので、タッチキーと同じ暗い色にする */
    for (int i = 0; i < app_tile_count; i++)
        copy_key_look(app_tiles[i], 0);
    for (int i = 0; i < deck_button_count; i++)
        copy_key_look(deck_buttons[i], 0);
    lv_obj_set_style_bg_color(pad_area, skin ? lv_color_hex(skin->ground) : lv_palette_darken(LV_PALETTE_GREY, 4), 0);
    lv_obj_set_style_bg_color(pad_strip,
                              skin ? lv_color_hex(skin->chip) : lv_palette_darken(LV_PALETTE_BLUE_GREY, 4), 0);
    if (skin) {
        /* パッドと帯は、下の背景が透けて見えるようにする */
        lv_obj_set_style_bg_opa(pad_area, 150, 0);
        lv_obj_set_style_bg_opa(pad_strip, 170, 0);
    }
    lv_chart_set_series_color(cpu_chart, cpu_series,
                              skin ? lv_color_hex(skin->accent) : lv_palette_main(LV_PALETTE_CYAN));
    lv_obj_set_hidden(header_line, look != LOOK_SPORT && look != LOOK_CYBER && look != LOOK_TERM);
    if (look == LOOK_CYBER || look == LOOK_TERM) {
        /* Cyber は水色のネオン、Term はミント色の蛍光体。線の外に光をにじませる */
        const uint32_t c = look == LOOK_CYBER ? 0x00F0FF : 0x9AF2DC;
        lv_obj_set_style_line_color(header_line, lv_color_hex(c), 0);
        lv_obj_set_style_shadow_width(header_line, 16, 0);
        lv_obj_set_style_shadow_color(header_line, lv_color_hex(c), 0);
        lv_obj_set_style_shadow_opa(header_line, LV_OPA_60, 0);
    } else {
        lv_obj_set_style_line_color(header_line, lv_color_hex(0xE8262F), 0);
        lv_obj_set_style_shadow_width(header_line, 0, 0);
    }
    headings_set_look(skin);
    refresh_chips();
    widgets_set_look(look);
    about_set_look(look);
    deck_set_look(look);
}

static chip_t chip(lv_obj_t *parent)
{
    chip_t c;
    c.box = lv_obj_create(parent);
    lv_obj_set_size(c.box, LV_SIZE_CONTENT, 48);
    lv_obj_set_scrollable(c.box, false);
    lv_obj_set_style_radius(c.box, 24, 0);
    lv_obj_set_style_border_width(c.box, 0, 0);
    lv_obj_set_style_pad_hor(c.box, 18, 0);
    lv_obj_set_style_pad_ver(c.box, 0, 0);
    lv_obj_set_style_bg_color(c.box, COLOR_MUTED, 0);
    c.label = text(c.box, &ui_font_20);
    lv_obj_set_style_text_color(c.label, lv_color_white(), 0);
    lv_obj_center(c.label);
    return c;
}

static void chip_set(chip_t *c, lv_color_t color, const char *s)
{
    lv_obj_set_style_bg_color(c->box, color, 0);
    lv_label_set_text(c->label, s);
}

/* 文字の幅（px） */
static int32_t text_width(const char *s, const lv_font_t *font)
{
    lv_point_t size;
    lv_text_get_size(&size, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

/* 固定幅で右寄せの欄。数字が変わっても札の幅と文字の位置が動かないように、
 * いちばん幅の広い値（widest）が入る幅にする */
static lv_obj_t *fixed_field(lv_obj_t *parent, const char *widest)
{
    lv_obj_t *l = text(parent, &ui_font_20);
    lv_obj_set_width(l, text_width(widest, &ui_font_20));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    return l;
}

/* CPU の札：「CPU」「使用率」「温度」の 3 つの欄に分ける */
static chip_t cpu_chip(lv_obj_t *parent)
{
    chip_t c = chip(parent);
    lv_obj_set_flex_flow(c.box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c.box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c.box, 8, 0);
    lv_label_set_text(c.label, "CPU");
    lbl_cpu = fixed_field(c.box, "100%");
    lbl_temp = fixed_field(c.box, "100C");
    return c;
}

static void show_tab(int tab, bool by_key);
static void release_all_keys(void);
static lv_obj_t *pc_notice;   /* 「PC につないでください」 */
static void pc_notice_update(void);
static void screen_idle_check(void);
static void screen_wake(void);
static void screen_key_seen(void);
static bool demo_mode;      /* 録画（recorder.c）の間 */

/* ---- 隠し機能：時計を 5 回叩くと動画（movie.h） ---- */

#define TAPS_TO_START   5
#define TAP_GAP_MS      700     /* これより間が空いたら数え直す */

static void toast_done(lv_timer_t *t)
{
    lv_obj_delete((lv_obj_t *)lv_timer_get_user_data(t));
    lv_timer_delete(t);
}

/* 画面の真ん中に、しばらく文字を出す */
static void toast(const char *msg)
{
    lv_obj_t *l = lv_label_create(lv_layer_top());
    lv_label_set_text(l, msg);
    lv_obj_set_style_bg_opa(l, LV_OPA_80, 0);
    lv_obj_set_style_bg_color(l, lv_color_black(), 0);
    lv_obj_set_style_pad_all(l, 16, 0);
    lv_obj_set_style_radius(l, 12, 0);
    lv_obj_center(l);
    lv_timer_create(toast_done, 4000, l);
}

static void clock_tapped(lv_event_t *e)
{
    (void)e;
    static uint32_t last_ms;
    static int taps;
    uint32_t now = lv_tick_get();
    taps = (now - last_ms <= TAP_GAP_MS) ? taps + 1 : 1;
    last_ms = now;
    if (taps < TAPS_TO_START)
        return;
    taps = 0;
    release_all_keys();
    trackpad_reset();
    /* 動画にも音があるので、鳴らしている音楽は一時停止にする */
    if (music_state() == MUSIC_PLAYING) {
        music_play_pause();
        media_refresh();
    }
    if (!actions.movie_path || !movie_start(actions.movie_path, true)) {
        char msg[700];
        snprintf(msg, sizeof msg, "No movie. Put a video (mp4) at\n%s\n(ffmpeg is needed)",
                 actions.movie_path ? actions.movie_path : "(no path)");
        toast(msg);
    }
}

static void tab_bar_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(e));
    if (id < TAB_COUNT)
        show_tab((int)id, false);
}

#define CLOCK_NUDGE 5   /* 時刻と日付を寄せる量（px） */

static void create_top(lv_obj_t *parent)
{
    lv_obj_t *top = lv_obj_create(parent);
    glass(top, LV_PART_MAIN, 110);
    lv_obj_set_size(top, SCREEN_W, TOP_H);
    lv_obj_set_style_radius(top, 0, 0);
    lv_obj_set_style_border_width(top, 0, 0);
    lv_obj_set_style_pad_hor(top, TOP_PAD, 0);
    lv_obj_set_style_pad_ver(top, 0, 0);
    lv_obj_set_style_pad_column(top, 0, 0);
    lv_obj_set_scrollable(top, false);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    /* 時計：時刻を大きく、日付をその下に小さく */
    lv_obj_t *clock = plain_box(top);
    lv_obj_set_size(clock, KEY_PITCH * 3 / 2 - TOP_PAD, LV_SIZE_CONTENT);   /* タブがキーの列から半分ずれる幅 */
    lv_obj_set_flex_flow(clock, LV_FLEX_FLOW_COLUMN);
    /* 隠し機能：時計を続けて 5 回叩くと動画が流れる */
    lv_obj_set_clickable(clock, true);
    lv_obj_add_event_cb(clock, clock_tapped, LV_EVENT_CLICKED, NULL);
    lbl_time = text(clock, &ui_font_40);
    heading(lbl_time);
    lbl_date = text(clock, &ui_font_14);
    lv_obj_set_style_text_color(lbl_date, lv_palette_main(LV_PALETTE_GREY), 0);
    /* 大きな字は上下に余白があり、2 行が離れて見えるので、時刻を下へ・日付を上へ寄せる（真ん中は動かさない） */
    lv_obj_set_style_translate_y(lbl_time, CLOCK_NUDGE, 0);
    lv_obj_set_style_translate_y(lbl_date, -CLOCK_NUDGE, 0);

    /* タブのボタン */
    static const char *tab_map[] = {
        LV_SYMBOL_KEYBOARD "  Keys", LV_SYMBOL_LIST "  Deck", LV_SYMBOL_GPS "  Pad", LV_SYMBOL_AUDIO "  Media", LV_SYMBOL_PLAY "  Apps",
        LV_SYMBOL_SETTINGS "  System", "",
    };
    tab_bar = lv_buttonmatrix_create(top);
    lv_buttonmatrix_set_map(tab_bar, tab_map);
    lv_buttonmatrix_set_button_ctrl_all(tab_bar, LV_BUTTONMATRIX_CTRL_CHECKABLE | LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_buttonmatrix_set_one_checked(tab_bar, true);
    lv_buttonmatrix_set_button_ctrl(tab_bar, TAB_KEYS, LV_BUTTONMATRIX_CTRL_CHECKED);
    /* 下のキーと同じ幅と間隔で、横は半分（80 px）ずらして並べる（使う人の指定） */
    lv_obj_set_size(tab_bar, TAB_COUNT * KEY_PITCH, 72);
    lv_obj_set_style_pad_ver(tab_bar, 4, 0);
    lv_obj_set_style_pad_hor(tab_bar, KEY_GAP / 2, 0);
    lv_obj_set_style_pad_column(tab_bar, KEY_GAP, 0);
    /* 並びの枠は出さない（ボタンだけを見せる。スキンでは、もともと枠がない） */
    lv_obj_set_style_border_width(tab_bar, 0, 0);
    lv_obj_set_style_text_font(tab_bar, &ui_font_20, 0);
    lv_obj_add_event_cb(tab_bar, tab_bar_cb, LV_EVENT_VALUE_CHANGED, NULL);
    glass_matrix(tab_bar);
    press_look(tab_bar, LV_PART_ITEMS | LV_STATE_PRESSED);

    /* 状態の札（右寄せ）：レイヤー、物理キーの出力先、電源、CPU と温度、RP2040 とのつながり */
    lv_obj_t *chips = plain_box(top);
    lv_obj_set_height(chips, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(chips, 1);
    lv_obj_set_style_pad_left(chips, TOP_PAD, 0);
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(chips, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(chips, 12, 0);
    chip_link = chip(chips);
    chip_layer = chip(chips);
    chip_out = chip(chips);
    chip_pwr = chip(chips);
    chip_sys = cpu_chip(chips);
}

static void update_clock(void)
{
    struct tm tm;
    platform_localtime(time(NULL), &tm);
    char buf[32];
    strftime(buf, sizeof buf, "%H:%M", &tm);
    lv_label_set_text(lbl_time, buf);
    strftime(buf, sizeof buf, "%a %d %b", &tm);
    lv_label_set_text(lbl_date, buf);
}

static void update_sysinfo(void)
{
    sysinfo_t s;
    sysinfo_read(&s);
    if (s.cpu_percent >= 0)
        lv_label_set_text_fmt(lbl_cpu, "%d%%", s.cpu_percent);
    else
        lv_label_set_text(lbl_cpu, "--");
    /* 温度がわからない（PC で試すときなど）ときも、欄は残して幅を変えない */
    if (s.temp_decic >= 0)
        lv_label_set_text_fmt(lbl_temp, "%dC", (s.temp_decic + 5) / 10);
    else
        lv_label_set_text(lbl_temp, "--");
    /* 熱いとき（70 °C 以上）は色で知らせる */
    lv_obj_set_style_bg_color(chip_sys.box, s.temp_decic >= 700 ? COLOR_WARN : COLOR_MUTED, 0);
    if (s.cpu_percent >= 0)
        lv_chart_set_next_value(cpu_chart, cpu_series, s.cpu_percent);
    if (lbl_ram && s.mem_total_mb > 0)
        lv_label_set_text_fmt(lbl_ram, "RAM %d / %d MB", s.mem_used_mb, s.mem_total_mb);
}

static void tick_1s(lv_timer_t *t)
{
    (void)t;
    update_clock();
    update_sysinfo();
    screen_idle_check();
    if (music_state() == MUSIC_PLAYING)
        media_refresh();        /* 鳴らした時間の表示 */
}

/* ---- Keys：タッチキー ---- */

/* RP2040 から届いた割り当て（keylabel.h の符号）。届くまでは、ファームの既定の割り当て
 * （firmware/rp2040/src/keymap.rs の 7〜10 行目と同じ。PC で試すとき用）を表示する */
static char codes[MAX_LAYERS][TOUCH_KEYS][CODE_LEN];
static bool have_code[MAX_LAYERS][TOUCH_KEYS];
#define DEFAULT_LAYERS 3
static const char *const default_codes[DEFAULT_LAYERS][TOUCH_KEYS] = {
    {   /* 0：F1〜F12 / Esc 1〜0 Bksp */
        "K3A", "K3B", "K3C", "K3D", "K3E", "K3F", "K40", "K41", "K42", "K43", "K44", "K45",
        "K29", "K1E", "K1F", "K20", "K21", "K22", "K23", "K24", "K25", "K26", "K27", "K2A",
    },
    {   /* 1：移動・編集、ScrLk、Pause、↑（ほかは空き） / Caps、数字の段にない記号、← ↓ →、Del */
        "K4A", "K4D", "K4B", "K4E", "K49", "K46", "K47", "K48", "-", "K52", "-", "-",
        "K39", "K35", "K2E", "K2F", "K30", "K31", "K33", "K34", "K50", "K51", "K4F", "K4C",
    },
    {   /* 2：メディアと明るさ / タブを開く */
        "KA8", "KAA", "KA9", "KAC", "KAE", "KAB", "KBE", "KBD", "-", "-", "-", "-",
        "U0", "U1", "U2", "U3", "-", "-", "-", "-", "-", "-", "-", "-",
    },
};

static char labels[TOUCH_KEYS][LABEL_LEN];
static const char *keys_map[TOUCH_KEYS + 2];
static lv_obj_t *keys_panel;
static bool labels_dirty = true;
static uint32_t keys_down;          /* 押しているタッチキー（ビット i） */
static uint32_t keys_held;          /* 指が載っていて、まだ打っていないタッチキー（Swipe to pad。keytap.h） */

/* 透過（T）は下のレイヤーを見る。RMK は「有効になっている下のレイヤー」を見るが、UI に届くのは
 * 一番上のレイヤーだけなので、今のレイヤーの次はレイヤー 0 を見る（スペースの長押しで 1 つだけ
 * レイヤーを重ねる、ふつうの使い方ではこれで合う） */
static const char *code_for(int layer, int i)
{
    const int order[2] = { layer, 0 };
    for (int k = 0; k < (layer > 0 ? 2 : 1); k++) {
        int l = order[k];
        const char *c = NULL;
        if (l < MAX_LAYERS && have_code[l][i])
            c = codes[l][i];
        else if (l < DEFAULT_LAYERS)
            c = default_codes[l][i];
        if (c && strcmp(c, "T") != 0)
            return c;
    }
    return "-";
}

static void refresh_labels(void)
{
    int layer = link_state()->layer;
    if (layer < 0)
        layer = 0;
    uint32_t empty = 0;     /* 何もしないキー（ビット i） */
    for (int i = 0; i < TOUCH_KEYS; i++) {
        keylabel_format(code_for(layer, i), labels[i], LABEL_LEN);
        /* buttonmatrix は空の文字 "" を並びの終わりとみなすので、空きのキーは空白 1 つにする */
        if (labels[i][0] == '\0') {
            snprintf(labels[i], LABEL_LEN, " ");
            empty |= 1u << i;
        }
    }
    lv_buttonmatrix_set_map(keys_matrix, keys_map);
    /* 印を付け直す（前のレイヤーの印が残らないよう、いったん消す）。空きのキーは薄く、押しているキーは押した色に */
    lv_buttonmatrix_clear_button_ctrl_all(keys_matrix, LV_BUTTONMATRIX_CTRL_DISABLED | LV_BUTTONMATRIX_CTRL_CHECKED);
    for (int i = 0; i < TOUCH_KEYS; i++) {
        if (empty & (1u << i))
            lv_buttonmatrix_set_button_ctrl(keys_matrix, (uint32_t)i, LV_BUTTONMATRIX_CTRL_DISABLED);
        if ((keys_down | keys_held) & (1u << i))
            lv_buttonmatrix_set_button_ctrl(keys_matrix, (uint32_t)i, LV_BUTTONMATRIX_CTRL_CHECKED);
    }
    labels_dirty = false;
}

void ui_set_touch_label(int layer, int index, const char *code)
{
    if (layer < 0 || layer >= MAX_LAYERS || index < 0 || index >= TOUCH_KEYS)
        return;
    snprintf(codes[layer][index], CODE_LEN, "%s", code);
    have_code[layer][index] = true;
    labels_dirty = true;    /* まとめて届くので、次の入力の周期でまとめて描き直す */
}

/* 押している・指が載っているキーに、印（CHECKED）を付ける */
static void show_key(int i)
{
    if ((keys_down | keys_held) & (1u << i))
        lv_buttonmatrix_set_button_ctrl(keys_matrix, (uint32_t)i, LV_BUTTONMATRIX_CTRL_CHECKED);
    else
        lv_buttonmatrix_clear_button_ctrl(keys_matrix, (uint32_t)i, LV_BUTTONMATRIX_CTRL_CHECKED);
}

/* PC で試すとき（線を開いていない）は、RP2040 の代わりに ACT を返す：文字や機能のキー（HID の
 * 0x04〜0x73）で `ACT`、Enter（0x28 とテンキーの 0x58）で `ACT,ENT`、修飾キーとレイヤーのキーで
 * `ACT,MOD`。RP2040 の判定（cm0_link.rs）をおおよそまねたもので、実機では何もしない */
static void echo_activity(int i)
{
    if (!link_is_dry_run() || demo_mode)
        return;
    int layer = link_state()->layer;
    const char *c = code_for(layer < 0 ? 0 : layer, i);
    long usage = c[0] == 'K' ? strtol(c + 1, NULL, 16) : 0;
    if (c[0] == 'M' || c[0] == 'L' || (usage >= 0xE0 && usage <= 0xE7)) {
        link_inject("ACT,MOD", platform_now_ms());
        return;
    }
    if (usage < 0x04 || usage > 0x73)
        return;
    link_inject(usage == 0x28 || usage == 0x58 ? "ACT,ENT" : "ACT", platform_now_ms());
}

static void set_key_down(int i, bool down)
{
    uint32_t bit = 1u << i;
    if (((keys_down & bit) != 0) == down)
        return;
    keys_down = down ? keys_down | bit : keys_down & ~bit;
    show_key(i);
    link_send_touch_key(i, down);
    if (down)
        echo_activity(i);
}

/* keytap.h（Swipe to pad）から：キーを打つ、指が載っている印を付ける */
static void tap_key(int i, bool down, void *user)
{
    (void)user;
    set_key_down(i, down);
}

static void tap_held(int i, bool held, void *user)
{
    (void)user;
    keys_held = held ? keys_held | (1u << i) : keys_held & ~(1u << i);
    show_key(i);
}

static const keytap_output_t keys_tap = { .key = tap_key, .held = tap_held };

static void release_all_keys(void)
{
    keytap_reset();     /* 載っていた指は打たない。打っている途中のキーは離す */
    deck_release();
    for (int i = 0; i < TOUCH_KEYS; i++)
        set_key_down(i, false);
}

static void swipe_to_pad(void);

/* 触れている指から、押しているキーを決める（マルチタッチなら同時押しできる） */
static void keys_input(const touch_contacts_t *c)
{
    widgets_input(c);   /* 上の Widget strip（スワイプで切り替え、ボタン） */
    lv_area_t a;
    lv_obj_get_coords(keys_matrix, &a);
    uint32_t now = 0;
    keytap_finger_t on_keys[TOUCH_MAX_CONTACTS];
    int on_keys_count = 0;
    for (int k = 0; k < c->count; k++) {
        const lv_point_t *p = &c->points[k];
        if (p->x < a.x1 || p->x > a.x2 || p->y < a.y1 || p->y > a.y2)
            continue;
        int col = (p->x - a.x1) / KEY_PITCH;
        int row = (p->y - a.y1) / KEY_PITCH;
        if (col >= 0 && col < KEY_COLS && row >= 0 && row < KEY_ROWS) {
            now |= 1u << (row * KEY_COLS + col);
            on_keys[on_keys_count++] = (keytap_finger_t){ row * KEY_COLS + col, p->x, p->y };
        }
    }
    if (settings()->swipe_pad != SWIPE_PAD_OFF) {
        /* 離したときに打つ。キーの上で指を動かしたら、打たずに Pad タブへ移る */
        if (keytap_update(on_keys, on_keys_count, c->count, lv_tick_get()))
            swipe_to_pad();
        return;
    }
    for (int i = 0; i < TOUCH_KEYS; i++)
        set_key_down(i, (now & (1u << i)) != 0);
}

/* Widget strip のボタンも、ほかのボタンと同じ見た目（押すと暗く、Glass では半透明）にする */
static void widget_button_style(lv_obj_t *b)
{
    press_look(b, LV_STATE_PRESSED);
    glass(b, LV_PART_MAIN, 150);
    glass(b, LV_PART_MAIN | LV_STATE_PRESSED, GLASS_SELECTED_OPA);
}

/* 知らせのベル（ポモドーロ）。Key sound が切でも鳴らす。録画と、隠し機能の動画の間は鳴らさない */
static void widget_chime(void)
{
    if (!demo_mode && !movie_playing())
        keysound_chime();
}

/* Widget strip の Muse の「開く」。Apps タブの一覧にあるものを動かす */
static const app_entry_t *muse_app(void)
{
    for (int i = 0; i < actions.app_count; i++)
        if (actions.apps[i].installed && strncmp(actions.apps[i].exec, "skjar-muse", 10) == 0)
            return &actions.apps[i];
    return NULL;
}

static void open_muse(void)
{
    if (actions.launch_app && muse_app())
        actions.launch_app(muse_app());
}

static void create_keys_panel(lv_obj_t *parent)
{
    keys_panel = plain_box(parent);
    lv_obj_set_size(keys_panel, SCREEN_W, BODY_H);

    for (int i = 0; i < TOUCH_KEYS; i++) {
        keys_map[i + (i >= KEY_COLS ? 1 : 0)] = labels[i];
    }
    keys_map[KEY_COLS] = "\n";
    keys_map[TOUCH_KEYS + 1] = "";

    /* キーは 2 段 × 160 px を面の一番下（物理キーに近い側）に寄せる。上の 1920 × 80 px は
     * Widget strip（ポモドーロ・タイマー、ニュースの電光掲示板など。widgets.h）。スワイプで切り替える */
    lv_obj_t *strip = plain_box(keys_panel);
    lv_obj_set_size(strip, SCREEN_W, BODY_H - KEY_ROWS * KEY_PITCH);
    lv_obj_align(strip, LV_ALIGN_TOP_MID, 0, 0);
    const widgets_hooks_t hooks = { .style_button = widget_button_style, .notify = toast, .chime = widget_chime,
                                    .font_path = actions.font_path, .muse_bridge = actions.muse_bridge,
                                    .open_muse = muse_app() ? open_muse : NULL };
    widgets_create(strip, &hooks);

    keys_matrix = lv_buttonmatrix_create(keys_panel);
    lv_obj_set_size(keys_matrix, SCREEN_W, KEY_ROWS * KEY_PITCH);
    lv_obj_align(keys_matrix, LV_ALIGN_BOTTOM_MID, 0, 0);
    /* 外側の余白 5 px ＋ 間 10 px で、キーは 150 px、ピッチは 160 px */
    lv_obj_set_style_pad_all(keys_matrix, KEY_GAP / 2, 0);
    lv_obj_set_style_pad_row(keys_matrix, KEY_GAP, 0);
    lv_obj_set_style_pad_column(keys_matrix, KEY_GAP, 0);
    lv_obj_set_style_border_width(keys_matrix, 0, 0);
    lv_obj_set_style_radius(keys_matrix, 0, 0);
    lv_obj_set_style_text_font(keys_matrix, &ui_font_28, 0);
    /* 押した・離したは keys_input で指から決める（LVGL のポインタは 1 本分しか持たないため） */
    lv_obj_set_clickable(keys_matrix, false);
    glass_matrix_with(keys_matrix, LV_STATE_CHECKED);
    /* 押しているキー（CHECKED の印で示す）は、テーマの「押した」と同じ見た目にする：
     * 色は普段のまま、黒を重ねて暗くする（press_look。テーマの CHECKED は明るい青になるため、
     * apply_look の copy_key_look で普段の色を上書きする） */
    press_look(keys_matrix, LV_PART_ITEMS | LV_STATE_CHECKED);

    /* 空きのキー（何もしない）は、目立たないよう、うっすら形だけ見せる */
    lv_obj_set_style_bg_opa(keys_matrix, LV_OPA_20, LV_PART_ITEMS | LV_STATE_DISABLED);
    lv_obj_set_style_border_opa(keys_matrix, LV_OPA_40, LV_PART_ITEMS | LV_STATE_DISABLED);
    lv_obj_set_style_shadow_width(keys_matrix, 0, LV_PART_ITEMS | LV_STATE_DISABLED);
    keytap_init(&keys_tap);
    refresh_labels();
}

/* ---- Pad：トラックパッド ---- */

static lv_obj_t *pad_panel;

static void tp_pointer(int dx, int dy, uint8_t buttons, void *user)
{
    (void)user;
    link_send_pointer(dx, dy, buttons);
}

static void tp_wheel(int v, int h, void *user)
{
    (void)user;
    link_send_wheel(v, h);
}

/* ピンチの間の Ctrl（左 Ctrl）。PC では Ctrl ＋ ホイールがズームになる */
static void tp_zoom_key(bool down, void *user)
{
    (void)user;
    link_send_key(0x07, 0xE0, down);
}

static bool point_in(const lv_obj_t *obj, const lv_point_t *p)
{
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    return p->x >= a.x1 && p->x <= a.x2 && p->y >= a.y1 && p->y <= a.y2;
}

/* パッドの上の指は動きに、帯の上の指はスクロールに、L / M / R の上の指はボタンにする
 * （マルチタッチなら同時に使える） */
static void pad_input(const touch_contacts_t *c)
{
    trackpad_frame_t f = { 0 };
    lv_point_t first = { 0, 0 };
    uint8_t side = 0;
    bool strip = false;
    float strip_y = 0;
    /* タッチキーの上から滑ってきた指（swipe_to_pad）は、離すまで、どこにあってもパッドの指にする
     * （Pad タブでは帯や L / M / R になる場所から滑りはじめても、そのままカーソルを動かせるように） */
    if (c->count == 0)
        pad_grab = false;
    else
        pad_touched_ms = lv_tick_get();
    for (int i = 0; i < c->count; i++) {
        const lv_point_t *p = &c->points[i];
        if (pad_grab || point_in(pad_area, p)) {
            f.x += (float)p->x;
            f.y += (float)p->y;
            f.count++;
            if (f.count == 1)
                first = *p;
            else if (f.count == 2)
                f.spread = hypotf((float)(p->x - first.x), (float)(p->y - first.y));
        } else if (point_in(pad_strip, p)) {
            if (!strip) {           /* 帯の指は 1 本だけ見る */
                strip = true;
                strip_y = (float)p->y;
            }
        } else if (point_in(pad_btn_left, p)) {
            side |= TRACKPAD_BTN_LEFT;
        } else if (point_in(pad_btn_middle, p)) {
            side |= TRACKPAD_BTN_MIDDLE;
        } else if (point_in(pad_btn_right, p)) {
            side |= TRACKPAD_BTN_RIGHT;
        }
    }
    if (f.count > 0) {
        f.x /= (float)f.count;
        f.y /= (float)f.count;
    }
    trackpad_set_side_buttons(side);
    lv_obj_set_state(pad_btn_left, LV_STATE_PRESSED, (side & TRACKPAD_BTN_LEFT) != 0);
    lv_obj_set_state(pad_btn_middle, LV_STATE_PRESSED, (side & TRACKPAD_BTN_MIDDLE) != 0);
    lv_obj_set_state(pad_btn_right, LV_STATE_PRESSED, (side & TRACKPAD_BTN_RIGHT) != 0);
    trackpad_strip_update(strip, strip_y);
    trackpad_update(&f, lv_tick_get());
    /* スワイプで開いて、しばらく触っていない：スワイプを始めたタブ（Keys か Deck）に戻る（Swipe to pad の Return） */
    if (pad_by_swipe && settings()->swipe_pad == SWIPE_PAD_RETURN && c->count == 0 &&
        lv_tick_get() - pad_touched_ms >= SWIPE_RETURN_MS)
        show_tab(swipe_tab, false);
}

static lv_obj_t *pad_button(lv_obj_t *parent, const char *label)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_width(b, LV_PCT(100));
    lv_obj_set_flex_grow(b, 1);
    /* キーと同じ色にする（ボタンの初期の色は明るい青。apply_look の copy_key_look）。押した見た目（テーマの
     * PRESSED：黒を重ねて暗く）は、pad_input で指から付ける（パッドを触りながら 2 本目の指で押しても暗くなる
     * ように）ので、LVGL には押させない */
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_clickable(b, false);
    press_look(b, LV_STATE_PRESSED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, label);
    lv_obj_center(l);
    glass(b, LV_PART_MAIN, GLASS_ITEM_OPA);
    glass(b, LV_PART_MAIN | LV_STATE_PRESSED, GLASS_PRESSED_OPA);
    return b;
}

static void create_pad_panel(lv_obj_t *parent)
{
    pad_panel = plain_box(parent);
    lv_obj_set_size(pad_panel, SCREEN_W, BODY_H);
    lv_obj_set_style_pad_all(pad_panel, 8, 0);
    lv_obj_set_style_pad_column(pad_panel, 8, 0);    /* 帯・パッド・ボタンの間は、外の余白と同じ */
    lv_obj_set_flex_flow(pad_panel, LV_FLEX_FLOW_ROW);

    pad_area = lv_obj_create(pad_panel);
    lv_obj_set_height(pad_area, LV_PCT(100));
    lv_obj_set_flex_grow(pad_area, 1);
    lv_obj_set_scrollable(pad_area, false);
    lv_obj_set_style_bg_color(pad_area, lv_palette_darken(LV_PALETTE_GREY, 4), 0);
    lv_obj_set_style_radius(pad_area, 16, 0);
    glass(pad_area, LV_PART_MAIN, 90);
    lv_obj_t *hint = lv_label_create(pad_area);
    lv_label_set_text(hint, "1 finger: move / tap: click / tap + drag: drag\n"
                            "2 fingers: scroll / pinch: zoom / tap: right click      3 fingers tap: middle click");
    lv_obj_set_style_text_color(hint, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_set_style_text_font(hint, &ui_font_14, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, 0);

    /* スクロールの帯（1 キー分の幅）。縦になぞるとスクロール */
    pad_strip = lv_obj_create(pad_panel);
    lv_obj_set_size(pad_strip, KEY_PITCH, LV_PCT(100));
    lv_obj_set_scrollable(pad_strip, false);
    lv_obj_set_style_bg_color(pad_strip, lv_palette_darken(LV_PALETTE_BLUE_GREY, 4), 0);
    lv_obj_set_style_radius(pad_strip, 16, 0);
    glass(pad_strip, LV_PART_MAIN, 110);
    lv_obj_t *arrows = lv_label_create(pad_strip);
    lv_label_set_text(arrows, LV_SYMBOL_UP "\n\nScroll\n\n" LV_SYMBOL_DOWN);
    lv_obj_set_style_text_align(arrows, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(arrows, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_center(arrows);

    /* L / M / R（1 キー分の幅）。左の端に置く（帯は右の端） */
    lv_obj_t *col = plain_box(pad_panel);
    lv_obj_move_to_index(col, 0);
    lv_obj_set_size(col, KEY_PITCH, LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    pad_btn_left = pad_button(col, "L");
    pad_btn_middle = pad_button(col, "M");
    pad_btn_right = pad_button(col, "R");

    static const trackpad_output_t out = { .pointer = tp_pointer, .wheel = tp_wheel, .zoom_key = tp_zoom_key };
    trackpad_init(&out);
}

/* ---- Media ---- */

static void bl_slider_cb(lv_event_t *e)
{
    backlight_set_level(lv_slider_get_value(lv_event_get_target_obj(e)));
}

/* 画面を消すまでの時間（秒。0 は消さない）。並びは下の screen_off_map と同じ */
static const int screen_off_choices[] = { 0, 5 * 60, 15 * 60, 30 * 60 };

static void screen_off_selector_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(e));
    if (id < COUNT(screen_off_choices)) {
        settings()->screen_off_s = screen_off_choices[id];
        settings_save();
    }
}

/* ボタンの相手（PC / SKJAR）と、CM0 で鳴らしている曲の表示 */
static lv_obj_t *media_source_matrix, *media_title, *media_status;

/* Key sound：キーを打つと、CM0 がタイプライターのような音を鳴らす（keysound.h）。
 * RP2040 からの 1 回の読み取りで、ACT と ACT,ENT が続けて届く（Enter）ので、読み終えてから 1 つだけ鳴らす */
static enum { KEY_NONE, KEY_TYPED, KEY_ENTER } key_heard;

/* ボタンは 1 つで、押すたびに 切 → Clack → Thock → Snap → 切 と回る。切のほかは、印（CHECKED）を付けて、
 * 音の種類の名前を出す */
static const char *key_sound_map[2];

/* Enter bell：Enter のときにベルを鳴らすか、ほかのキーと同じ音にするか。Key sound が切の間は、押せない */
static const char *enter_bell_map[2];
static lv_obj_t *enter_bell_button;

static void enter_bell_show(void)
{
    lv_obj_t *eb = enter_bell_button;
    if (!eb)
        return;
    bool on = settings()->enter_bell;
    enter_bell_map[0] = on ? LV_SYMBOL_BELL "  Enter bell" : LV_SYMBOL_BELL "  Bell off";
    enter_bell_map[1] = "";
    lv_buttonmatrix_set_map(eb, enter_bell_map);
    /* set_map は、ボタンの数が同じだと前の印を残す（set_button_ctrl も足すだけ）。前の DISABLED / CHECKED を消してから付け直す */
    lv_buttonmatrix_clear_button_ctrl_all(eb, LV_BUTTONMATRIX_CTRL_DISABLED | LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_buttonmatrix_set_button_ctrl_all(eb, LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG);
    if (!settings()->key_sound)
        lv_buttonmatrix_set_button_ctrl(eb, 0, LV_BUTTONMATRIX_CTRL_DISABLED);
    else if (on)
        lv_buttonmatrix_set_button_ctrl(eb, 0, LV_BUTTONMATRIX_CTRL_CHECKED);
}

static void enter_bell_cb(lv_event_t *e)
{
    (void)e;
    if (!settings()->key_sound)
        return;
    settings()->enter_bell = !settings()->enter_bell;
    settings_save();
    enter_bell_show();
    fprintf(stderr, "enter bell: %d\n", settings()->enter_bell);
    if (!demo_mode) {       /* Enter で鳴る音を、1 回鳴らして聞かせる（録画の間は鳴らさない） */
        if (settings()->enter_bell)
            keysound_enter();
        else
            keysound_key();
    }
}

static void key_sound_show(lv_obj_t *ks)
{
    static const char *const names[] = { "Key sound off", "Clack", "Thock", "Snap" };
    static char label[32];
    int k = settings()->key_sound;
    snprintf(label, sizeof label, LV_SYMBOL_KEYBOARD "  %s", names[k]);
    key_sound_map[0] = label;
    key_sound_map[1] = "";
    lv_buttonmatrix_set_map(ks, key_sound_map);
    /* 切に戻ったとき、前の印（CHECKED）が残らないように消す */
    lv_buttonmatrix_clear_button_ctrl_all(ks, LV_BUTTONMATRIX_CTRL_CHECKED);
    /* 知らせ（VALUE_CHANGED）は、離したときに受ける（CLICK_TRIG） */
    lv_buttonmatrix_set_button_ctrl_all(ks, LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG);
    if (k > 0) {
        lv_buttonmatrix_set_button_ctrl(ks, 0, LV_BUTTONMATRIX_CTRL_CHECKED);
        keysound_set_style(k - 1);
    }
    enter_bell_show();
}

static void key_sound_cb(lv_event_t *e)
{
    settings()->key_sound = (settings()->key_sound + 1) % (KEYSOUND_STYLES + 1);
    settings_save();
    key_sound_show(lv_event_get_target_obj(e));
    fprintf(stderr, "keysound: %d\n", settings()->key_sound);
    if (settings()->key_sound && !demo_mode)
        keysound_key();     /* 選んだ音を、1 回鳴らして聞かせる（録画の間は鳴らさない） */
}
/* CM0 から出す音の音量：数字とスライダー。ボタンの相手が PC のときも出す（CM0 の音量で、PC の音量ではない。
 * PC のときにも CM0 が鳴らす音のため） */
static lv_obj_t *media_volume_label, *media_volume_slider;
#define VOLUME_BOX_W 548        /* 音量の枠の幅（px） */
#define VOLUME_APPLY_MS 100    /* スライダーを動かしている間、音量を合わせる間隔（そのたびに amixer を動かすので） */

static void media_refresh(void)
{
    if (!media_title)
        return;
    if (music_muted())
        lv_label_set_text(media_volume_label, LV_SYMBOL_MUTE);
    else
        lv_label_set_text_fmt(media_volume_label, LV_SYMBOL_VOLUME_MAX " %d", music_volume());
    /* 指で動かしている間は、スライダーを動かさない（指の位置から外れないように） */
    if (!lv_slider_is_dragged(media_volume_slider) && lv_slider_get_value(media_volume_slider) != music_volume())
        lv_slider_set_value(media_volume_slider, music_volume(), LV_ANIM_OFF);
    if (settings()->media_source == MEDIA_PC) {
        lv_obj_set_style_text_font(media_title, &ui_font_28, 0);
        lv_label_set_text(media_title, "Media keys are sent to the PC");
        lv_label_set_text(media_status, "");
        return;
    }
    char buf[640];
    if (music_count() == 0) {
        lv_obj_set_style_text_font(media_title, &ui_font_28, 0);
        snprintf(buf, sizeof buf, "No music in %s", music_dir());
        lv_label_set_text(media_title, buf);
        lv_label_set_text(media_status, "");
        return;
    }
    /* 曲名に英数字でない字（日本語など）があれば、日本語のフォントで出す（なければ、その字は出ない） */
    const char *title = music_title();
    const lv_font_t *font = &ui_font_28;
    for (const char *p = title; *p; p++) {
        if ((unsigned char)*p >= 0x80) {
            const lv_font_t *jp = widgets_japanese_font();
            if (jp)
                font = jp;
            break;
        }
    }
    lv_obj_set_style_text_font(media_title, font, 0);
    if (strcmp(lv_label_get_text(media_title), title) != 0)
        lv_label_set_text(media_title, title);
    music_state_t st = music_state();
    unsigned sec = (unsigned)(music_elapsed_ms() / 1000);
    snprintf(buf, sizeof buf, "%s  %u:%02u    %d / %d",
             st == MUSIC_PLAYING ? LV_SYMBOL_PLAY : st == MUSIC_PAUSED ? LV_SYMBOL_PAUSE : LV_SYMBOL_STOP,
             sec / 60, sec % 60, music_index() + 1, music_count());
    lv_label_set_text(media_status, buf);
}

/* 音量のスライダー：動かしている間は VOLUME_APPLY_MS ごとに音量を合わせ、指を離したときに合わせて保存する */
static void media_volume_cb(lv_event_t *e)
{
    static uint32_t applied_ms;
    lv_event_code_t code = lv_event_get_code(e);
    int v = (int)lv_slider_get_value(lv_event_get_target_obj(e));
    if (code == LV_EVENT_VALUE_CHANGED) {
        if (lv_tick_elaps(applied_ms) < VOLUME_APPLY_MS)
            return;
    } else if (v == music_volume() && !music_muted()) {
        if (settings()->music_volume != v) {    /* 離した：動かしている間に合わせ終えている。保存だけ */
            settings()->music_volume = v;
            settings_save();
        }
        return;
    }
    applied_ms = lv_tick_get();
    music_set_volume(v);
    if (code != LV_EVENT_VALUE_CHANGED) {
        settings()->music_volume = music_volume();
        settings_save();
    }
    media_refresh();
}

/* 相手を替える。SKJAR にしたら曲を探し直し、PC にしたら鳴らしている曲を止める */
static void media_set_source(media_source_t source)
{
    if (media_pressed >= 0) {       /* PC に押したままのキーを残さない */
        link_send_key(keys_media[media_pressed].page, keys_media[media_pressed].usage, false);
        media_pressed = -1;
    }
    settings()->media_source = source;
    if (source == MEDIA_LOCAL)
        music_rescan();
    else
        music_stop();
    lv_buttonmatrix_set_button_ctrl(media_source_matrix, (uint32_t)source, LV_BUTTONMATRIX_CTRL_CHECKED);
    media_refresh();
}

static void media_source_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(e));
    if (id <= MEDIA_LOCAL && (media_source_t)id != settings()->media_source) {
        media_set_source((media_source_t)id);
        settings_save();
    }
}

/* 曲が終わったら次の曲へ（music_poll）。表示もそのときに直す */
static void music_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (music_poll())
        media_refresh();
}

static void create_media_panel(lv_obj_t *parent, lv_obj_t **panel)
{
    *panel = plain_box(parent);
    lv_obj_set_size(*panel, SCREEN_W, BODY_H);
    lv_obj_set_style_pad_all(*panel, 12, 0);
    lv_obj_set_style_pad_row(*panel, 12, 0);
    lv_obj_set_flex_flow(*panel, LV_FLEX_FLOW_COLUMN);

    /* 上の行：ボタンの相手（PC / SKJAR）と、鳴らしている曲 */
    lv_obj_t *src = lv_obj_create(*panel);
    lv_obj_set_size(src, LV_PCT(100), 76);
    lv_obj_set_scrollable(src, false);
    lv_obj_set_flex_flow(src, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(src, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(src, 28, 0);
    lv_obj_set_style_pad_ver(src, 8, 0);
    glass(src, LV_PART_MAIN, 90);
    static const char *source_map[] = { "PC", "SKJAR", "" };
    media_source_matrix = lv_buttonmatrix_create(src);
    lv_buttonmatrix_set_map(media_source_matrix, source_map);
    lv_buttonmatrix_set_button_ctrl_all(media_source_matrix,
                                        LV_BUTTONMATRIX_CTRL_CHECKABLE | LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_buttonmatrix_set_one_checked(media_source_matrix, true);
    lv_obj_set_size(media_source_matrix, 300, LV_PCT(100));
    /* 並びの枠は出さない（ボタンのすき間に枠の線が見えないように） */
    lv_obj_set_style_border_width(media_source_matrix, 0, 0);
    lv_obj_set_style_pad_all(media_source_matrix, 0, 0);
    lv_buttonmatrix_set_button_ctrl(media_source_matrix, (uint32_t)settings()->media_source,
                                    LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(media_source_matrix, media_source_cb, LV_EVENT_VALUE_CHANGED, NULL);
    glass_matrix(media_source_matrix);
    press_look(media_source_matrix, LV_PART_ITEMS | LV_STATE_PRESSED);
    media_title = lv_label_create(src);
    heading(media_title);
    lv_label_set_long_mode(media_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_flex_grow(media_title, 1);
    lv_obj_set_height(media_title, LV_SIZE_CONTENT);
    media_status = text(src, &ui_font_28);
    /* Key sound と Enter bell は 1 組なので、ほかよりすき間を詰めて並べる（右端） */
    lv_obj_t *sound = plain_box(src);
    lv_obj_set_size(sound, LV_SIZE_CONTENT, LV_PCT(100));
    lv_obj_set_flex_flow(sound, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(sound, 8, 0);
    /* Key sound の切と、音の種類 */
    lv_obj_t *ks = lv_buttonmatrix_create(sound);
    key_sound_show(ks);
    lv_obj_set_size(ks, 270, LV_PCT(100));
    lv_obj_set_style_pad_all(ks, 0, 0);
    lv_obj_add_event_cb(ks, key_sound_cb, LV_EVENT_VALUE_CHANGED, NULL);
    glass_matrix(ks);
    press_look(ks, LV_PART_ITEMS | LV_STATE_PRESSED);
    /* Enter でベルを鳴らすか（Key sound の右） */
    lv_obj_t *eb = enter_bell_button = lv_buttonmatrix_create(sound);
    enter_bell_show();
    lv_obj_set_size(eb, 230, LV_PCT(100));
    lv_obj_set_style_pad_all(eb, 0, 0);
    lv_obj_add_event_cb(eb, enter_bell_cb, LV_EVENT_VALUE_CHANGED, NULL);
    glass_matrix(eb);
    press_look(eb, LV_PART_ITEMS | LV_STATE_PRESSED);
    keysound_init();

    music_init(settings_music_dir(), settings()->music_mixer, settings()->music_volume);
    /* 保存してある音量に合わせておく（音楽を鳴らさなくても、キーの音がこの音量で鳴るように） */
    music_set_volume(settings()->music_volume);
    if (settings()->media_source == MEDIA_LOCAL)
        music_rescan();
    lv_timer_create(music_timer_cb, 200, NULL);

    static const char *map[COUNT(keys_media) + 1];
    for (size_t i = 0; i < COUNT(keys_media); i++)
        map[i] = keys_media[i].label;
    map[COUNT(keys_media)] = "";
    lv_obj_t *m = lv_buttonmatrix_create(*panel);
    lv_buttonmatrix_set_map(m, map);
    lv_buttonmatrix_set_button_ctrl_all(m, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_obj_set_style_text_font(m, &ui_font_28, 0);
    lv_obj_set_width(m, LV_PCT(100));
    lv_obj_set_flex_grow(m, 1);
    lv_obj_add_event_cb(m, media_event_cb, LV_EVENT_ALL, NULL);
    glass_matrix(m);
    press_look(m, LV_PART_ITEMS | LV_STATE_PRESSED);

    /* 下の行：音量の枠と、画面（Backlight と Screen off）の枠を、すき間を空けて並べる */
    lv_obj_t *bottom = plain_box(*panel);
    lv_obj_set_size(bottom, LV_PCT(100), 80);
    lv_obj_set_flex_flow(bottom, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bottom, 12, 0);

    /* CM0 から出す音の音量：数字（幅は「100」のときで決めておき、数字が変わってもスライダーが動かないように
     * する）とスライダー。枠の幅は、スライダーが右の Backlight のスライダーと同じくらいの長さになるように決めた */
    lv_obj_t *vol = lv_obj_create(bottom);
    lv_obj_set_size(vol, VOLUME_BOX_W, LV_PCT(100));
    lv_obj_set_scrollable(vol, false);
    lv_obj_set_flex_flow(vol, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(vol, 32, 0);
    glass(vol, LV_PART_MAIN, 90);
    media_volume_label = text(vol, &ui_font_28);
    lv_obj_set_width(media_volume_label, text_width(LV_SYMBOL_VOLUME_MAX " 100", &ui_font_28));
    media_volume_slider = lv_slider_create(vol);
    lv_slider_set_range(media_volume_slider, 0, 100);
    lv_slider_set_value(media_volume_slider, settings()->music_volume, LV_ANIM_OFF);
    lv_obj_set_flex_grow(media_volume_slider, 1);
    lv_obj_add_event_cb(media_volume_slider, media_volume_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(media_volume_slider, media_volume_cb, LV_EVENT_RELEASED, NULL);

    lv_obj_t *row = lv_obj_create(bottom);
    lv_obj_set_height(row, LV_PCT(100));
    lv_obj_set_flex_grow(row, 1);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 32, 0);
    glass(row, LV_PART_MAIN, 90);
    /* 太陽のアイコン（LVGL の記号にないので icons.c で描く）と「Backlight」 */
    lv_obj_t *title = plain_box(row);
    lv_obj_set_size(title, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(title, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(title, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(title, 10, 0);
    lv_obj_t *sun = icon_create(title, icon_sun(26), lv_color_white());
    lv_obj_t *l = lv_label_create(title);
    lv_label_set_text(l, "Backlight");
    lv_obj_set_style_image_recolor(sun, lv_obj_get_style_text_color(l, LV_PART_MAIN), 0);
    bl_slider = lv_slider_create(row);
    lv_slider_set_range(bl_slider, BACKLIGHT_MIN, 255);
    lv_slider_set_value(bl_slider, backlight_level(), LV_ANIM_OFF);
    lv_obj_set_flex_grow(bl_slider, 1);
    lv_obj_add_event_cb(bl_slider, bl_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    bl_note = lv_label_create(row);
    lv_label_set_text(bl_note, "");

    /* 触らず、打たずにいたら画面を消すまでの時間（残像と消費電力のため。下の「画面を消す」）。
     * ui.conf に選べない値（試すときの 10 秒など）が書いてあれば、どれも選ばれていない表示になる */
    lv_obj_t *off_title = lv_label_create(row);
    lv_label_set_text(off_title, LV_SYMBOL_EYE_CLOSE "  Screen off");
    static const char *screen_off_map[] = { "Never", "5 min", "15 min", "30 min", "" };
    lv_obj_t *off = lv_buttonmatrix_create(row);
    lv_buttonmatrix_set_map(off, screen_off_map);
    lv_buttonmatrix_set_button_ctrl_all(off, LV_BUTTONMATRIX_CTRL_CHECKABLE | LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_buttonmatrix_set_one_checked(off, true);
    lv_obj_set_size(off, 520, LV_PCT(100));
    lv_obj_set_style_border_width(off, 0, 0);   /* 並びの枠は出さない（ボタンのすき間に線が見えないように） */
    lv_obj_set_style_pad_all(off, 0, 0);
    for (uint32_t i = 0; i < COUNT(screen_off_choices); i++)
        if (settings()->screen_off_s == screen_off_choices[i])
            lv_buttonmatrix_set_button_ctrl(off, i, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(off, screen_off_selector_cb, LV_EVENT_VALUE_CHANGED, NULL);
    glass_matrix(off);
    press_look(off, LV_PART_ITEMS | LV_STATE_PRESSED);
    media_refresh();
}

/* ---- System ---- */

/* サイバーデッキモードへ：UI を閉じて、コンソールに戻る（戻るときはコンソールで skjar と打つ） */
static void console_cb(lv_event_t *e)
{
    (void)e;
    if (actions.open_console)
        actions.open_console();
}

/* 押すと動くボタン（大きめ） */
static lv_obj_t *action_button(lv_obj_t *parent, const char *label, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_width(b, LV_PCT(100));
    lv_obj_set_flex_grow(b, 1);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    press_look(b, LV_STATE_PRESSED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_font(l, &ui_font_28, 0);
    lv_obj_center(l);
    glass(b, LV_PART_MAIN, 150);
    glass(b, LV_PART_MAIN | LV_STATE_PRESSED, GLASS_SELECTED_OPA);
    return b;
}

static void swipe_selector_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(e));
    if (id <= SWIPE_PAD_RETURN) {
        settings()->swipe_pad = (swipe_pad_t)id;
        settings_save();
        release_all_keys();
    }
}

static void return_selector_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(e));
    if (id <= RETURN_ALWAYS) {
        settings()->return_mode = (return_mode_t)id;
        settings_save();
    }
}

static void uf2_cb(lv_event_t *e)
{
    (void)e;
    link_send_uf2();
}

static void poweroff_cb(lv_event_t *e)
{
    (void)e;
    if (actions.poweroff)
        actions.poweroff();
}

/* Regulatory & licenses の画面のボタンの見た目（押したときに暗くする） */
static void about_button_style(lv_obj_t *b)
{
    press_look(b, LV_STATE_PRESSED);
}

static void about_cb(lv_event_t *e)
{
    (void)e;
    about_open();
}

/* Wi-Fi の接続先を変える別アプリ（software/system/wifi/ の skjar-wifi）。Apps タブのタイルと同じく、UI を手放して
 * 動かし、終わったら UI が System タブで出直す */
static void wifi_cb(lv_event_t *e)
{
    (void)e;
    if (actions.launch_app && actions.wifi_app && actions.wifi_app->installed)
        actions.launch_app(actions.wifi_app);
}

/* System タブの列に並べるボタン。trigger は LV_EVENT_LONG_PRESSED（押し続けると動く）か LV_EVENT_CLICKED */
static lv_obj_t *column_button(lv_obj_t *parent, const char *label, lv_event_cb_t cb, lv_event_code_t trigger)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_width(b, LV_PCT(100));
    lv_obj_set_flex_grow(b, 1);
    lv_obj_add_event_cb(b, cb, trigger, NULL);
    press_look(b, LV_STATE_PRESSED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, label);
    lv_obj_center(l);
    glass(b, LV_PART_MAIN, 150);
    glass(b, LV_PART_MAIN | LV_STATE_PRESSED, GLASS_SELECTED_OPA);
    return b;
}

static void look_selector_cb(lv_event_t *e)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(e));
    if (id < LOOK_COUNT) {
        settings()->look = (look_t)id;
        settings_save();
        apply_look(settings()->look);
    }
}

static void widget_selector_cb(lv_event_t *e)
{
    lv_obj_t *m = lv_event_get_target_obj(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(m);
    int w = (int)id + 1;    /* 0 は None */
    if (w >= SETTINGS_WIDGETS)
        return;
    settings()->widgets[w] = lv_buttonmatrix_has_button_ctrl(m, id, LV_BUTTONMATRIX_CTRL_CHECKED);
    fprintf(stderr, "widgets: %s %s\n", widgets_name((widget_id_t)w), settings()->widgets[w] ? "on" : "off");
    settings_save();
    widgets_refresh();
}

/* 選ぶボタンの並びと見出し。icon を渡すと、見出しの前に描いたアイコン（icons.h）を置く
 * （渡さないときは、見出しの文字に LVGL の記号を入れて使う） */
static lv_obj_t *selector(lv_obj_t *parent, const lv_image_dsc_t *icon, const char *title, const char **map,
                          int width)
{
    lv_obj_t *col = lv_obj_create(parent);
    lv_obj_set_size(col, width, LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(col, false);
    glass(col, LV_PART_MAIN, 90);
    lv_obj_t *head = plain_box(col);
    lv_obj_set_size(head, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 10, 0);
    lv_obj_t *img = icon ? icon_create(head, icon, lv_color_white()) : NULL;
    lv_obj_t *l = lv_label_create(head);
    lv_label_set_text(l, title);
    if (img)
        lv_obj_set_style_image_recolor(img, lv_obj_get_style_text_color(l, LV_PART_MAIN), 0);
    lv_obj_t *m = lv_buttonmatrix_create(col);
    lv_buttonmatrix_set_map(m, map);
    lv_buttonmatrix_set_button_ctrl_all(m, LV_BUTTONMATRIX_CTRL_CHECKABLE | LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_buttonmatrix_set_one_checked(m, true);
    lv_obj_set_width(m, LV_PCT(100));
    lv_obj_set_flex_grow(m, 1);
    /* 並びの枠は出さず、枠のぶんの余白も取らない（箱の中に、ボタンだけを並べる） */
    lv_obj_set_style_border_width(m, 0, 0);
    lv_obj_set_style_pad_all(m, 0, 0);
    lv_obj_set_style_pad_row(m, 8, 0);
    lv_obj_set_style_pad_column(m, 8, 0);
    glass_matrix(m);
    press_look(m, LV_PART_ITEMS | LV_STATE_PRESSED);
    return m;
}

/* System タブの余白：列の間、列の中の箱やボタンの間（選ぶボタンの間は selector() の 8） */
#define SYS_COL_GAP   24
#define SYS_ROW_GAP   12

/* 箱を縦に重ねる列。width が 0 なら、残りの幅を取る */
static lv_obj_t *system_column(lv_obj_t *parent, int width)
{
    lv_obj_t *c = plain_box(parent);
    if (width > 0) {
        lv_obj_set_size(c, width, LV_PCT(100));
    } else {
        lv_obj_set_height(c, LV_PCT(100));
        lv_obj_set_flex_grow(c, 1);
    }
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, SYS_ROW_GAP, 0);
    return c;
}

/* 列の中で、高さを grow の割合で分け合う */
static void share_height(lv_obj_t *o, int grow)
{
    lv_obj_set_height(o, 0);
    lv_obj_set_flex_grow(o, grow);
}

/* 見出しのある枠（Cyberdeck mode、CPU）。selector() の箱と同じ見た目 */
static lv_obj_t *titled_box(lv_obj_t *parent, const char *title)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_set_width(box, LV_PCT(100));
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(box, false);
    glass(box, LV_PART_MAIN, 90);
    lv_obj_t *l = lv_label_create(box);
    lv_label_set_text(l, title);
    return box;
}

/*
 * System タブは、左から 4 つの列に並べる（まとまりの名前は画面には出さない）。
 *   コンソールと状態  Cyberdeck mode（Open console）、その下に CPU のグラフとメモリ
 *   画面              Look、Widget strip
 *   入力              Back on typing、Swipe to pad（同じ高さ）
 *   本体              Wi-Fi、Regulatory & licenses、RP2040 UF2 (hold)、Power off (hold)（危ない電源を右下の隅に）
 */
static void create_system_panel(lv_obj_t *parent, lv_obj_t **panel)
{
    *panel = plain_box(parent);
    lv_obj_set_size(*panel, SCREEN_W, BODY_H);
    lv_obj_set_style_pad_all(*panel, 12, 0);
    lv_obj_set_style_pad_column(*panel, SYS_COL_GAP, 0);
    lv_obj_set_flex_flow(*panel, LV_FLEX_FLOW_ROW);

    /* ---- コンソールと状態 ---- */
    lv_obj_t *left = system_column(*panel, 400);

    /* サイバーデッキモードへ（このタッチ UI はキーボードモード。物理キーは PC に行く） */
    lv_obj_t *deck = titled_box(left, LV_SYMBOL_KEYBOARD "  Cyberdeck mode");
    share_height(deck, 1);
    action_button(deck, "> _  Open console", console_cb);
    lv_obj_t *deck_hint = lv_label_create(deck);
    lv_label_set_text(deck_hint, "Type  skjar  in the console to come back");
    lv_obj_set_style_text_font(deck_hint, &ui_font_14, 0);
    lv_obj_set_style_text_color(deck_hint, lv_palette_main(LV_PALETTE_GREY), 0);
    /* 字の幅の広い見た目（Term）でも切れないよう、入りきらなければ折り返す */
    lv_label_set_long_mode(deck_hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(deck_hint, LV_PCT(100));

    /* CPU の使用率（直近 60 秒）とメモリ */
    lv_obj_t *stats = titled_box(left, "CPU (60 s)");
    share_height(stats, 1);
    cpu_chart = lv_chart_create(stats);
    lv_obj_set_width(cpu_chart, LV_PCT(100));
    lv_obj_set_flex_grow(cpu_chart, 1);
    glass(cpu_chart, LV_PART_MAIN, 90);
    lbl_ram = text(stats, &ui_font_20);
    lv_chart_set_type(cpu_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(cpu_chart, 60);
    lv_chart_set_axis_range(cpu_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_div_line_count(cpu_chart, 5, 7);
    lv_chart_set_update_mode(cpu_chart, LV_CHART_UPDATE_MODE_SHIFT);
    lv_obj_set_style_size(cpu_chart, 0, 0, LV_PART_INDICATOR);
    cpu_series = lv_chart_add_series(cpu_chart, lv_palette_main(LV_PALETTE_CYAN), LV_CHART_AXIS_PRIMARY_Y);

    /* ---- 画面：残りの幅を取る ---- */
    lv_obj_t *screen = system_column(*panel, 0);

    /* 見た目は 6 つあるので 3 つずつ 2 段に並べる。下の Widget strip も 2 段なので、同じ高さにする */
    static const char *look_map[] = { "Plain", "Glass", "Steam", "\n", "Sport", "Cyber", "Term", "" };
    look_selector = selector(screen, icon_palette(22), "Look", look_map, LV_PCT(100));
    lv_buttonmatrix_set_button_ctrl(look_selector, (uint32_t)settings()->look, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(look_selector, look_selector_cb, LV_EVENT_VALUE_CHANGED, NULL);
    share_height(lv_obj_get_parent(look_selector), 1);

    /* Widget strip に出すもの（いくつでも選べる。None はいつも出す）。1 段に 3 つ */
    /* 並びは widget_id_t の順（Widget strip でも、None の右にこの順で並ぶ） */
    static const char *widget_map[] = { "Typing", "Pomodoro", "Weather", "\n", "News", "Muse", " ", "" };    /* 最後の空きは、幅をそろえるため */
    lv_obj_t *widget_selector = selector(screen, NULL, LV_SYMBOL_LIST "  Widget strip", widget_map, LV_PCT(100));
    share_height(lv_obj_get_parent(widget_selector), 1);
    lv_buttonmatrix_set_one_checked(widget_selector, false);
    /* 押したとき（入・切が変わる前）ではなく、離したとき（変わったあと）に知らせてもらう */
    lv_buttonmatrix_set_button_ctrl_all(widget_selector, LV_BUTTONMATRIX_CTRL_CLICK_TRIG);
    lv_buttonmatrix_set_button_ctrl(widget_selector, SETTINGS_WIDGETS - 1, LV_BUTTONMATRIX_CTRL_HIDDEN);
    for (int i = 1; i < SETTINGS_WIDGETS; i++)
        if (settings()->widgets[i])
            lv_buttonmatrix_set_button_ctrl(widget_selector, (uint32_t)(i - 1), LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(widget_selector, widget_selector_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* ---- 入力：2 つの箱は同じ高さ ---- */
    lv_obj_t *input = system_column(*panel, 380);

    /* 文字を打ったら Keys タブに戻るか（戻らない / Peek：一時的に開いたタブ（USER キーか、Swipe to pad で開いた）だけ / いつでも） */
    static const char *return_map[] = { "Never", "Peek", "Always", "" };
    return_selector = selector(input, NULL, LV_SYMBOL_LOOP "  Back on typing", return_map, LV_PCT(100));
    lv_buttonmatrix_set_button_ctrl(return_selector, (uint32_t)settings()->return_mode, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(return_selector, return_selector_cb, LV_EVENT_VALUE_CHANGED, NULL);
    share_height(lv_obj_get_parent(return_selector), 1);

    /* タッチキーの上で指を動かすと Pad タブへ移る（Stay と Return の間、タッチキーは離したときに打つ。keytap.h）。
     * Return は、移ったあとパッドを触らないまま SWIPE_RETURN_MS たつと、Keys タブに戻る（文字を打ったときに戻るかは
     * Back on typing。スワイプで開いた Pad は Peek に数える） */
    static const char *swipe_map[] = { "Off", "Stay", "Return", "" };
    lv_obj_t *swipe_selector = selector(input, NULL, LV_SYMBOL_SHUFFLE "  Swipe to pad", swipe_map, LV_PCT(100));
    lv_buttonmatrix_set_button_ctrl(swipe_selector, (uint32_t)settings()->swipe_pad, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(swipe_selector, swipe_selector_cb, LV_EVENT_VALUE_CHANGED, NULL);
    share_height(lv_obj_get_parent(swipe_selector), 1);

    /* ---- 本体：Wi-Fi、技適・ライセンスの画面を開くボタンと、押し続けると動くボタン（UF2、電源） ---- */
    lv_obj_t *device = system_column(*panel, 340);
    /* Wi-Fi の接続先（別アプリ）。入っていなければ薄くして叩けなくする */
    lv_obj_t *wifi_btn = column_button(device, LV_SYMBOL_WIFI "  Wi-Fi", wifi_cb, LV_EVENT_CLICKED);
    if (!actions.wifi_app || !actions.wifi_app->installed) {
        lv_obj_add_state(wifi_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(wifi_btn, LV_OPA_50, 0);
    }
    /* 技適の表示とライセンス（about.h）。叩けば開く（System タブを開いてから 1 回） */
    column_button(device, LV_SYMBOL_FILE "  Regulatory & licenses", about_cb, LV_EVENT_CLICKED);
    column_button(device, LV_SYMBOL_DOWNLOAD "  RP2040 UF2 (hold)", uf2_cb, LV_EVENT_LONG_PRESSED);
    column_button(device, LV_SYMBOL_POWER "  Power off (hold)", poweroff_cb, LV_EVENT_LONG_PRESSED);
}

/* ---- Apps：コンソールから起動するアプリのタイル ---- */

#define APP_TILE_W 300

static void app_tile_cb(lv_event_t *e)
{
    const app_entry_t *app = lv_event_get_user_data(e);
    if (actions.launch_app)
        actions.launch_app(app);
}

static void create_apps_panel(lv_obj_t *parent, lv_obj_t **panel)
{
    /* タイルを横に並べる（幅は数によらず APP_TILE_W。画面に入るのは 6 枚）。入りきらなければ、横になぞって
     * 送る。送れることが分かるよう、下のスクロールバーは触っていなくても出しておく */
    *panel = plain_box(parent);
    lv_obj_set_size(*panel, SCREEN_W, BODY_H);
    lv_obj_set_style_pad_all(*panel, 12, 0);
    lv_obj_set_style_pad_column(*panel, 16, 0);
    lv_obj_set_flex_flow(*panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_scrollable(*panel, true);
    lv_obj_set_scroll_dir(*panel, LV_DIR_HOR);
    bool overflow = 12 + actions.app_count * (APP_TILE_W + 16) - 16 + 12 > SCREEN_W;
    lv_obj_set_scrollbar_mode(*panel, overflow ? LV_SCROLLBAR_MODE_ON : LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_width(*panel, 6, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_bottom(*panel, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(*panel, LV_OPA_60, LV_PART_SCROLLBAR);

    if (actions.app_count <= 0) {
        lv_obj_set_flex_align(*panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *none = lv_label_create(*panel);
        lv_label_set_text_fmt(none, "No apps installed\n%s", actions.apps_dir ? actions.apps_dir : "");
        lv_obj_set_style_text_align(none, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(none, lv_palette_main(LV_PALETTE_GREY), 0);
        return;
    }

    for (int i = 0; i < actions.app_count; i++) {
        const app_entry_t *app = &actions.apps[i];
        lv_obj_t *b = lv_button_create(*panel);
        lv_obj_set_size(b, APP_TILE_W, LV_PCT(100));
        lv_obj_set_style_pad_all(b, 20, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(b, 12, 0);
        lv_obj_add_event_cb(b, app_tile_cb, LV_EVENT_CLICKED, (void *)app);
        press_look(b, LV_STATE_PRESSED);
        glass(b, LV_PART_MAIN, 150);
        glass(b, LV_PART_MAIN | LV_STATE_PRESSED, GLASS_SELECTED_OPA);
        if (app_tile_count < (int)COUNT(app_tiles))
            app_tiles[app_tile_count++] = b;

        lv_obj_t *info = b;
        lv_image_header_t header;
        if (lv_image_decoder_get_info(app->preview, &header) == LV_RESULT_OK) {
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_set_style_clip_corner(b, true, 0);
            lv_obj_t *preview = lv_image_create(b);
            lv_obj_set_size(preview, LV_PCT(100), APP_TILE_W / 4);
            lv_image_set_inner_align(preview, LV_IMAGE_ALIGN_CONTAIN);
            lv_image_set_src(preview, app->preview);
            info = plain_box(b);
            lv_obj_set_clickable(info, false);
            lv_obj_set_width(info, LV_PCT(100));
            lv_obj_set_flex_grow(info, 1);
            lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_hor(info, 20, 0);
            lv_obj_set_style_pad_bottom(info, 20, 0);
            lv_obj_set_style_pad_row(info, 12, 0);
        }
        lv_obj_t *name = lv_label_create(info);
        lv_label_set_text(name, app->name);
        lv_obj_set_style_text_font(name, &ui_font_40, 0);
        lv_obj_t *about = lv_label_create(info);
        lv_label_set_text(about, app->about);
        lv_label_set_long_mode(about, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(about, LV_PCT(100));
        lv_obj_set_flex_grow(about, 1);
        lv_obj_set_style_text_font(about, &ui_font_20, 0);
        lv_obj_set_style_text_opa(about, LV_OPA_80, 0);
        /* タイルの下の注記。ふつうのアプリは、動いている間は物理キーを CM0 が受け取る（PC には打てない）ので、
         * 何も書かない。動いている間もキーを PC に送るアプリ（keys=pc）だけ、そう書く。
         * 実行ファイルが入っていないアプリは、薄くして叩けなくし、探したコマンドを出す */
        lv_obj_t *note = NULL;
        if (!app->installed) {
            char cmd[sizeof app->exec];
            snprintf(cmd, sizeof cmd, "%s", app->exec);
            cmd[strcspn(cmd, " \t")] = '\0';
            note = lv_label_create(info);
            lv_label_set_text_fmt(note, LV_SYMBOL_WARNING "  Not installed (%s)", cmd);
            lv_obj_add_state(b, LV_STATE_DISABLED);
            lv_obj_set_style_opa(b, LV_OPA_50, 0);
        } else if (app->keys_to_pc) {
            note = lv_label_create(info);
            lv_label_set_text(note, LV_SYMBOL_KEYBOARD "  Keys stay on the PC");
        }
        if (note) {
            lv_obj_set_style_text_font(note, &ui_font_14, 0);
            lv_obj_set_style_text_opa(note, LV_OPA_70, 0);
        }
    }
}

/* ---- タブの切り替え ---- */

/* ---- Deck のボタンの上の指 ---- */

static void deck_tap_key(int i, bool down, void *user)
{
    (void)user;
    deck_view_press(i, down);
}

static void deck_tap_held(int i, bool held, void *user)
{
    (void)user;
    deck_view_touch(i, held);
}

static const keytap_output_t deck_tap = { .key = deck_tap_key, .held = deck_tap_held };

/* タブを替えたら、触れている指がすべて離れるまで入力を読まない。替える前から触れていた指
 * （タブを開くタッチキーを押した指など）が、新しいタブで叩いたことにならないように */
static bool wait_release;

/* 上の帯のボタンは LVGL のクリックで動く。並びの上の指だけをここで読む。Keys タブと同じく、Swipe to pad が
 * Off なら触れた瞬間に押し、Stay か Return なら離したときに押す（なぞったら、押さずに Pad へ移る）。
 * Keys タブと違い、指が隣のボタンや上の帯から滑ってきても押さない（誤って配信を切る、などを防ぐ） */
static void deck_input(const touch_contacts_t *c)
{
    static int contacts_before, on_before;
    static uint64_t before;
    keytap_finger_t on[TOUCH_MAX_CONTACTS];
    int n = 0;
    uint64_t now = 0;
    for (int k = 0; k < c->count; k++) {
        int key = deck_view_key_at(c->points[k].x, c->points[k].y);
        if (key < 0)
            continue;
        now |= 1ull << key;
        on[n++] = (keytap_finger_t){ key, c->points[k].x, c->points[k].y };
    }
    bool more = c->count > contacts_before, slid_in = n > on_before && !more;
    contacts_before = c->count;
    on_before = n;
    uint64_t was = before;
    before = now;
    if (slid_in) {      /* 帯から滑り込んだ：すべての指が離れるまで読まない */
        release_all_keys();
        contacts_before = on_before = 0;
        before = 0;
        wait_release = true;
        return;
    }
    if (settings()->swipe_pad != SWIPE_PAD_OFF) {
        if (keytap_update(on, n, c->count, lv_tick_get())) {
            contacts_before = on_before = 0;
            before = 0;
            swipe_to_pad();
        }
        return;
    }
    for (int i = 0; i < DECK_KEYS_MAX; i++) {
        uint64_t bit = 1ull << i;
        if ((now & bit) && !(was & bit) && more) {
            deck_view_touch(i, true);
            deck_view_press(i, true);
        } else if (!(now & bit) && (was & bit)) {
            deck_view_press(i, false);
        }
    }
}

static lv_obj_t *panels[TAB_COUNT];
static int active_tab = TAB_KEYS;
/* 「PC につないで」のお知らせ：PC がない間（pc_missing）出す。そこから Apps を開いたときと、アプリから戻ったとき
 * （notice_off_tab）は、そのタブを見ている間だけ引っ込める（PC がなくても、アプリは使えるように） */
static bool pc_missing;
static int notice_off_tab = -1;

static void pc_notice_update(void)
{
    if (pc_notice)
        lv_obj_set_hidden(pc_notice, !pc_missing || active_tab == notice_off_tab);
}
static int return_tab = TAB_KEYS;   /* 戻る先 */
static bool opened_peek;    /* いまのタブを、一時的に開いた（USER キーか、Swipe to pad） */

static void show_tab(int tab, bool by_key)
{
    if (tab < 0 || tab >= TAB_COUNT)
        return;
    if (tab == active_tab) {
        /* 開いているタブのキーをもう一度押したら、元のタブに戻る */
        if (by_key && tab != return_tab)
            show_tab(return_tab, false);
        return;
    }

    /* 離れるタブの、押しっぱなしを片付ける */
    if (active_tab == TAB_KEYS) {
        release_all_keys();
        widgets_release();
    }
    if (active_tab == TAB_PAD) {
        trackpad_reset();
        pad_grab = false;
        pad_by_swipe = false;
        lv_obj_set_state(pad_btn_left, LV_STATE_PRESSED, false);
        lv_obj_set_state(pad_btn_middle, LV_STATE_PRESSED, false);
        lv_obj_set_state(pad_btn_right, LV_STATE_PRESSED, false);
    }

    if (active_tab == TAB_DECK)
        release_all_keys();
    if (tab == TAB_KEYS || tab == TAB_DECK)
        keytap_init(tab == TAB_KEYS ? &keys_tap : &deck_tap);

    return_tab = active_tab;
    opened_peek = by_key;
    active_tab = tab;
    wait_release = true;
    for (int i = 0; i < TAB_COUNT; i++)
        lv_obj_set_hidden(panels[i], i != tab);
    lv_buttonmatrix_set_button_ctrl(tab_bar, (uint32_t)tab, LV_BUTTONMATRIX_CTRL_CHECKED);
    if (tab != notice_off_tab)
        notice_off_tab = -1;
    pc_notice_update();
}

/* タッチキーか Deck のボタンの上で指を動かした（Swipe to pad）：Pad タブへ移り、その指をそのままトラックパッドの指にする。
 * 指が離れるのを待たない（show_tab の wait_release を取り消す）。滑ってきた指は、すぐ離してもクリックにしない */
static void swipe_to_pad(void)
{
    swipe_tab = active_tab;
    show_tab(TAB_PAD, false);
    opened_peek = true;     /* スワイプで開いた Pad も、USER キーで開いたときと同じく一時的なもの（Peek） */
    wait_release = false;
    pad_grab = true;
    pad_by_swipe = true;
    pad_touched_ms = lv_tick_get();
    trackpad_continue_swipe();
}

/* 「PC につないで」のお知らせの Apps：お知らせを引っ込めて、Apps タブを開く */
static void notice_apps_cb(lv_event_t *e)
{
    (void)e;
    notice_off_tab = TAB_APPS;
    show_tab(TAB_APPS, false);
    pc_notice_update();     /* もう Apps タブだったときも */
}

void ui_user_key(int id, bool pressed)
{
    if (pressed)
        screen_key_seen();
    /* USER0〜4 は Keys / Pad / Media / Apps / System、USER6 は Deck（USER5 は電源キーで、RP2040 が自分で扱う。
     * タブの並びとは違うが、使っているキーマップの割り当てを変えないよう、Deck は後ろに足した） */
    static const int user_tabs[] = { TAB_KEYS, TAB_PAD, TAB_MEDIA, TAB_APPS, TAB_SYSTEM, -1, TAB_DECK };
    if (pressed && id >= 0 && id < (int)COUNT(user_tabs))
        show_tab(user_tabs[id], true);
}

void ui_enter(void)
{
    key_heard = KEY_ENTER;
}

/* Keys タブに戻さないのは、Pad で Ctrl を押しながらクリックする、などのため */
void ui_other_key(bool modifier)
{
    if (modifier && key_heard == KEY_NONE)
        key_heard = KEY_TYPED;
    screen_key_seen();
}

void ui_keys_done(void)
{
    /* 録画の間と、隠し機能の動画の間（動画の音がある）は鳴らさない */
    if (key_heard != KEY_NONE && settings()->key_sound && !demo_mode && !movie_playing()) {
        if (key_heard == KEY_ENTER && settings()->enter_bell)
            keysound_enter();
        else
            keysound_key();
    }
    key_heard = KEY_NONE;
}

const char *ui_tab(void)
{
    return active_tab == TAB_KEYS ? "keys" : active_tab == TAB_SYSTEM ? "system" : "apps";
}

void ui_shutdown(void)
{
    deck_shutdown();
    widgets_shutdown();
    keysound_cleanup();
}

void ui_activity(void)
{
    if (key_heard == KEY_NONE)
        key_heard = KEY_TYPED;
    screen_key_seen();
    widgets_key_activity();     /* Widget strip の Typing が数える */
    /* Keys では何もしない（打っている最中なので） */
    if (active_tab == TAB_KEYS)
        return;
    return_mode_t mode = settings()->return_mode;
    /* 打ったら戻るかは、Back on typing だけで決める（Swipe to pad の Return は、触らずにたったときだけ） */
    if (mode == RETURN_ALWAYS || (mode == RETURN_PEEK && opened_peek)) {
        /* 戻る先は、いつも Keys（打ち始めたのだから。開く前に見ていたタブではない）。
         * 戻ったあとは、USER0 をもう一度押しても、いま出てきたタブへは行かない */
        show_tab(TAB_KEYS, false);
        return_tab = TAB_KEYS;
    }
}

/* 10 ms ごと：開いているタブが指を使うものなら、指を読んで渡す */
/* ---- 録画（recorder.c）：台本どおりに見せる ---- */

static touch_contacts_t demo_contacts;  /* 台本の指（finger） */
static bool demo_fingers;               /* 台本の指を読む（離したあと、もう 1 回読むまで） */

void ui_demo_start(void)
{
    demo_mode = true;
}

void ui_demo_tab(int tab)
{
    show_tab(tab, false);
}

void ui_demo_touch_key(int index, bool down)
{
    if (index >= 0 && index < TOUCH_KEYS)
        set_key_down(index, down);
}

void ui_demo_finger(int x, int y, bool down)
{
    demo_contacts.count = down ? 1 : 0;
    demo_contacts.points[0] = (lv_point_t){ x, y };
    demo_fingers = true;
}

void ui_demo_look(int look)
{
    if (look < LOOK_PLAIN || look >= LOOK_COUNT)
        return;
    settings()->look = (look_t)look;
    /* 1 つだけ選べる並びなので、印を付ければ、ほかの印は外れる */
    lv_buttonmatrix_set_button_ctrl(look_selector, (uint32_t)look, LV_BUTTONMATRIX_CTRL_CHECKED);
    apply_look(settings()->look);
}

void ui_demo_media(int source, int button)
{
    if (source == MEDIA_PC || source == MEDIA_LOCAL)
        media_set_source((media_source_t)source);
    if (button >= 0 && settings()->media_source == MEDIA_LOCAL)
        music_button((uint32_t)button);
}

void ui_demo_movie(void)
{
    if (!actions.movie_path || !movie_start(actions.movie_path, false))     /* 録画に音は入らない */
        fprintf(stderr, "record: no movie (%s)\n", actions.movie_path ? actions.movie_path : "no path");
}

/* ---- 画面を消す ----
 *
 * 触らず、打たずに設定の時間がたったら、画面を消す（同じ絵を出し続けたときの液晶の残像と、消費電力のため）。
 * バックライトを消すだけでは画素は同じ絵で動き続けるので、表示そのものを止める：
 *   消す：黒い面で覆う → バックライト 0 → パネルの表示を止める（actions.screen_power。実機は DRM の DPMS）
 *   戻す：表示を戻す → バックライト → 黒い面を消す
 * LCD の電源（LCD_EN）は切らない。切ると、パネルの基板のマイコン（I²C の 0x45）も止まる。戻すときに
 * その立ち上がりが間に合わないと、パネルのドライバは通信の失敗を知らせずに初期化を終えるので、画面が
 * 消えたまま、UI は点いたつもりになる。DPMS だけでも、ドライバがパネルのリセットと電源（avdd / iovcc）を切る。
 * 戻すきっかけは、キー（RP2040 の ACT と USER）と、画面を叩くこと。
 * 戻すのに叩いた指は、離れるまでどのボタンも押さない。
 * 消している間は、タッチキーを出していないと RP2040 に知らせ（ALIVE の引数）、物理キーだけで打てる
 * キーマップにしてもらう（docs/protocol.md の 2.6） */

static lv_obj_t *screen_cover;      /* 消している間、画面を覆う黒い面。NULL なら点いている */
static lv_timer_t *screen_wake_timer;
static uint32_t last_key_ms;        /* 最後にキーが押された時刻（lv_tick） */

static void screen_cover_pressed(lv_event_t *e)
{
    (void)e;
    screen_wake();
}

static void screen_off(void)
{
    if (screen_cover)
        return;
    fprintf(stderr, "screen: off\n");
    release_all_keys();
    widgets_release();
    trackpad_reset();
    /* いちばん上の層に置く（「PC につないで」や Regulatory & licenses の画面よりも上） */
    screen_cover = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(screen_cover);
    lv_obj_set_size(screen_cover, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(screen_cover, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(screen_cover, lv_color_black(), 0);
    lv_obj_set_clickable(screen_cover, true);
    lv_obj_add_event_cb(screen_cover, screen_cover_pressed, LV_EVENT_PRESSED, NULL);
    lv_refr_now(NULL);      /* 黒を描いてから止める */
    backlight_set_on(false);
    if (actions.screen_power)
        actions.screen_power(false);
    link_set_touch_keys(false);
}

static void screen_show(void)
{
    if (screen_wake_timer) {
        lv_timer_delete(screen_wake_timer);
        screen_wake_timer = NULL;
    }
    if (!screen_cover)
        return;
    if (actions.screen_power)
        actions.screen_power(true);
    backlight_set_on(true);
    link_set_touch_keys(true);
    lv_obj_delete(screen_cover);
    screen_cover = NULL;
    /* 戻すのに叩いた指が、下のボタンやタッチキーを押さないように */
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        lv_indev_wait_release(i);
    wait_release = true;
    lv_display_trigger_activity(lv_display_get_default());
    last_key_ms = lv_tick_get();
    fprintf(stderr, "screen: on\n");
}

static void screen_wake_timer_cb(lv_timer_t *t)
{
    (void)t;
    screen_show();
}

static void screen_wake(void)
{
    if (!screen_cover || screen_wake_timer)
        return;
    /* 黒い面のイベントの中からも呼ばれるので、面を消すのは次のタイマーで */
    screen_wake_timer = lv_timer_create(screen_wake_timer_cb, 1, NULL);
}

/* キーが押された（ACT、USER）：無操作の時間を数え直し、消していたら戻す */
static void screen_key_seen(void)
{
    last_key_ms = lv_tick_get();
    screen_wake();
}

/* 1 秒ごと：設定の時間、指もキーもなければ消す */
static void screen_idle_check(void)
{
    int limit_s = settings()->screen_off_s;
    if (screen_cover || limit_s <= 0 || demo_mode)
        return;
    if (movie_playing()) {      /* 隠し機能の動画を見ている間は消さない */
        lv_display_trigger_activity(lv_display_get_default());
        return;
    }
    uint32_t touch_idle = lv_display_get_inactive_time(NULL);
    uint32_t key_idle = lv_tick_elaps(last_key_ms);
    uint32_t idle = touch_idle < key_idle ? touch_idle : key_idle;
    if (idle >= (uint32_t)limit_s * 1000u)
        screen_off();
}

void ui_screen_restore(void)
{
    screen_show();
}

static void input_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (labels_dirty)
        refresh_labels();
    if (screen_cover)
        return;     /* 消している間は、タッチキーもトラックパッドも読まない */
    /* 動画を流している間は、指を読まない。止めたあとは、止めるのに叩いた指が離れるまで待つ */
    static bool was_playing;
    if (movie_playing()) {
        if (!was_playing) {
            release_all_keys();
            widgets_release();
        }
        was_playing = true;
        return;
    }
    if (was_playing) {
        was_playing = false;
        wait_release = true;
    }
    /* 選ぶ画面（Weather の場所、News のジャンル）や「PC につないで」のお知らせが出ている間は、
     * それを LVGL のクリックで操作する（Regulatory & licenses の画面も同じ）。下に隠れたタッチキーや帯が押されないよう、指を渡さない。
     * 閉じたあとは、叩いた指が離れるまで待つ */
    static bool was_picking;
    if (widgets_picker_open() || about_is_open() || (pc_notice && !lv_obj_is_hidden(pc_notice))) {
        if (!was_picking) {
            release_all_keys();
            widgets_release();
        }
        was_picking = true;
        return;
    }
    if (was_picking) {
        was_picking = false;
        wait_release = true;
    }
    if (active_tab != TAB_KEYS && active_tab != TAB_DECK && active_tab != TAB_PAD)
        return;
    touch_contacts_t c;
    if (demo_mode) {
        /* 録画中は、台本が押したキー（touch）を指の状態で上書きしない。台本の指（finger）があるときだけ読む */
        if (!demo_fingers) {
            wait_release = false;   /* 台本の指は、置いていない間は離れている */
            if (active_tab != TAB_PAD)
                return;
            demo_contacts.count = 0;    /* Pad は、指がない間も読む（しばらく触らないと Keys に戻る、のため） */
        }
        c = demo_contacts;
        demo_fingers = c.count > 0;
    } else {
        touch_source_read(&c);
    }
    if (wait_release) {
        if (c.count > 0)
            return;
        wait_release = false;
    }
    if (active_tab == TAB_KEYS)
        keys_input(&c);
    else if (active_tab == TAB_DECK)
        deck_input(&c);
    else
        pad_input(&c);
}

/* Deck タブのボタン（ページの切り替え）。色は apply_look が、Apps のタイルと同じ暗い色にする */
static lv_obj_t *deck_button(lv_obj_t *parent, const char *label, lv_event_cb_t cb)
{
    lv_obj_t *b = action_button(parent, label, cb);
    if (deck_button_count < (int)COUNT(deck_buttons))
        deck_buttons[deck_button_count++] = b;
    return b;
}

void ui_create(const ui_actions_t *a)
{
    if (a)
        actions = *a;

    lv_obj_t *scr = lv_screen_active();
    skin_init(lv_obj_get_display(scr));     /* 部品を作る前に */
    lv_obj_set_scrollable(scr, false);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scr, 0, 0);

    create_top(scr);

    body = plain_box(scr);
    lv_obj_set_size(body, SCREEN_W, BODY_H);
    create_keys_panel(body);
    create_pad_panel(body);
    static const deck_hooks_t deck_hooks = { .button = deck_button, .font = widgets_japanese_small_font };
    panels[TAB_DECK] = deck_create(body, SCREEN_W, BODY_H, &deck_hooks);
    create_media_panel(body, &panels[TAB_MEDIA]);
    create_system_panel(body, &panels[TAB_SYSTEM]);
    create_apps_panel(body, &panels[TAB_APPS]);
    panels[TAB_KEYS] = keys_panel;
    panels[TAB_PAD] = pad_panel;
    for (int i = 0; i < TAB_COUNT; i++)
        lv_obj_set_hidden(panels[i], i != TAB_KEYS);

    /* 「PC につないでください」：このタッチ UI はキーボードモードなので、PC がないと使えない。
     * コンソール（サイバーデッキモード）へも移れるようにする。RP2040 が USB,0 と知らせてきたら出す */
    pc_notice = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(pc_notice);
    lv_obj_set_size(pc_notice, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(pc_notice, LV_OPA_90, 0);
    lv_obj_set_style_bg_color(pc_notice, lv_color_black(), 0);
    lv_obj_set_flex_flow(pc_notice, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pc_notice, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(pc_notice, 28, 0);
    lv_obj_t *msg = lv_label_create(pc_notice);
    lv_label_set_text(msg, LV_SYMBOL_USB "  Connect SKJAR to a PC (USB-C port A) to use it as a keyboard");
    lv_obj_set_style_text_font(msg, &ui_font_28, 0);
    lv_obj_set_style_text_color(msg, lv_color_white(), 0);
    /* Open console と、アプリが入っていれば Apps（PC がなくても、アプリは使える）を横に並べる */
    lv_obj_t *btn_row = plain_box(pc_notice);
    lv_obj_set_size(btn_row, actions.app_count > 0 ? 900 : 520, 110);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(btn_row, 24, 0);
    lv_obj_set_height(action_button(btn_row, "> _  Open console", console_cb), LV_PCT(100));
    if (actions.app_count > 0)
        lv_obj_set_height(action_button(btn_row, LV_SYMBOL_PLAY "  Apps", notice_apps_cb), LV_PCT(100));
    /* PC がないときも、技適の表示とライセンスを開けるように */
    lv_obj_t *about_btn = lv_button_create(pc_notice);
    lv_obj_add_event_cb(about_btn, about_cb, LV_EVENT_CLICKED, NULL);
    press_look(about_btn, LV_STATE_PRESSED);
    lv_obj_t *about_label = lv_label_create(about_btn);
    lv_label_set_text(about_label, LV_SYMBOL_FILE "  Regulatory & licenses");
    lv_obj_set_hidden(pc_notice, true);

    about_create(about_button_style);

    /* Sport、Cyber、Term のライン：ヘッダーの下の縁に、端から端まで 1 本（太さ 3 px）。色は apply_look。指は通す */
    static const lv_point_precise_t line_points[] = { { 0, 0 }, { SCREEN_W, 0 } };
    header_line = lv_line_create(scr);
    lv_line_set_points(header_line, line_points, 2);
    lv_obj_set_ignore_layout(header_line, true);
    lv_obj_set_pos(header_line, 0, TOP_H - 3);
    lv_obj_set_clickable(header_line, false);
    lv_obj_set_style_line_width(header_line, 3, 0);

    /* 背景の画像（画面の一番奥）。見た目の設定に合わせて出す */
    background_create(scr, actions.background_png);
    apply_look(settings()->look);

    touch_source_open(lv_obj_get_display(scr), NULL);
    lv_timer_create(input_timer_cb, 10, NULL);

    ui_show_link_state(link_state());
    update_clock();
    update_sysinfo();
    lv_timer_create(tick_1s, 1000, NULL);

    /* アプリから戻ったとき：起動したタブ（Apps、Wi-Fi なら System）から。PC がなくても、お知らせを重ねない */
    if (actions.start_in_apps || actions.start_in_system) {
        notice_off_tab = actions.start_in_apps ? TAB_APPS : TAB_SYSTEM;
        show_tab(notice_off_tab, false);
    }
}

/* 札の色を、いまの見た目で塗り直す */
static void refresh_chips(void)
{
    lv_obj_set_style_bg_color(chip_sys.box, COLOR_MUTED, 0);    /* 熱いときの色は、次の 1 秒で戻る */
    ui_show_link_state(link_state());
}

void ui_show_link_state(const link_state_t *s)
{
    if (!chip_link.box)
        return;     /* 画面を作る前 */
    char buf[48];

    /* RP2040 とのつながり：切れているときだけ出す */
    chip_set(&chip_link, COLOR_BAD, LV_SYMBOL_WARNING "  RP2040");
    lv_obj_set_hidden(chip_link.box, s->connected);

    /* レイヤー：0 以外は目立つ色に（タッチキーの中身が変わっている） */
    if (s->layer >= 0)
        snprintf(buf, sizeof buf, "L%d", s->layer);
    else
        snprintf(buf, sizeof buf, "L?");
    chip_set(&chip_layer, s->layer > 0 ? COLOR_ACCENT : COLOR_MUTED, buf);
    labels_dirty = true;    /* レイヤーが変わるとタッチキーの表示も変わる */

    /* キーの送り先（RP2040 が決める） */
    const char *out = s->out == LINK_OUT_PC ? "PC" : s->out == LINK_OUT_CM0 ? "CM0"
                    : s->out == LINK_OUT_NONE ? "none" : "?";
    snprintf(buf, sizeof buf, LV_SYMBOL_KEYBOARD "  %s", out);
    chip_set(&chip_out, s->out == LINK_OUT_NONE ? COLOR_WARN : COLOR_MUTED, buf);

    /* 電源：使っているポートと電流宣言。色は気づいてほしいときだけ：3A と 1.5A は普段の色
     * （1.5A もバックライトを絞るだけで、普段使いでありうる）、Default（CM0 と画面が止まる）は赤 */
    const char *cur = s->current == LINK_CURRENT_3A ? "3A" : s->current == LINK_CURRENT_1A5 ? "1.5A"
                    : s->current == LINK_CURRENT_DEFAULT ? "Default" : "?";
    lv_color_t pc = s->current == LINK_CURRENT_DEFAULT ? COLOR_BAD : COLOR_MUTED;
    if (s->port)
        snprintf(buf, sizeof buf, LV_SYMBOL_CHARGE "  %c  %s", s->port, cur);
    else
        snprintf(buf, sizeof buf, LV_SYMBOL_CHARGE "  ?");
    chip_set(&chip_pwr, pc, buf);

    /* PC につながっていなければ（RP2040 が USB,0 と知らせてきたら）、案内を出す */
    pc_missing = s->connected && s->pc_connected == 0;
    pc_notice_update();

    /* バックライトの上限 */
    backlight_set_limit(s->bl_max);
    if (s->bl_max < 255)
        lv_label_set_text_fmt(bl_note, "limit %d", s->bl_max);
    else
        lv_label_set_text(bl_note, "");
}
