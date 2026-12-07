#include "about.h"

#include <stdio.h>

#include "icons.h"
#include "skin.h"

/* ---- 技適 ----
 *
 * 番号は、総務省の技適の検索で確かめた CM0 の工事設計認証（2026-12-03。docs/references/README.md の
 * giteki-020-260249）。対象の特定無線設備は「Raspberry Pi Compute Module 0 又は Raspberry Pi Compute
 * Module Zero」、2.4 GHz 帯（Wi-Fi 2412〜2472 MHz、Bluetooth 2402〜2480 MHz）のみ。
 *
 * 組み込んだ製品に同じ表示を付けてよいのは、組み込んだ CM0 に付いている表示を目視などで確かめたとき
 * （規則 第 20 条第 2 項）。アンテナは認証の試験報告書に載っている ED-ANT-C（HD0110-WIFI-ANT V2.0）を
 * そのまま使うこと。どちらも現物で確かめた（2026-12-03）ので GITEKI_CONFIRMED は 1。個体やアンテナを
 * 替えて確かめ直すまでの間は 0 にすると、画面に「仮」（PROVISIONAL）と出る（docs/open-items.md）。 */
#ifndef GITEKI_CONFIRMED
#define GITEKI_CONFIRMED 1
#endif
#define GITEKI_NUMBER "020-260249"
#define GITEKI_MARK_PX 168      /* 約 19 mm（1 px = 0.1145 mm）。大きさの数値の決まりはなく「容易に識別」 */

#include "licenses.inc"     /* 他者のライセンスの原文（tools/make_licenses.py が書く） */

/* 手で書く項目（本文は英語。UI のフォントは ASCII だけ） */
static const char about_skjar[] =
    "SKJAR - (c) 2026 hringdrifi\n"
    "\n"
    "Hardware design files (schematics, PCB layouts, enclosure): CERN-OHL-S-2.0\n"
    "Software (RP2040 firmware, this touch UI, scripts): MIT (see \"SKJAR software (MIT)\")\n"
    "Documentation: CC BY-SA 4.0\n"
    "\n"
    "Source Location (complete source of the hardware and software):\n"
    "https://github.com/hringdrifi/skjar\n"
    "\n"
    "The full licence texts are in the LICENSES/ folder of the source.\n";

static const char about_os[] =
    "Operating system: Raspberry Pi OS Lite (64-bit), based on Debian.\n"
    "\n"
    "Linux kernel: GPL-2.0 (with the Linux syscall note).\n"
    "  Licence text: /usr/share/common-licenses/GPL-2\n"
    "  Source: https://github.com/raspberrypi/linux\n"
    "\n"
    "Every package installed on this device carries its copyright and licence in "
    "/usr/share/doc/<package>/copyright. Common licence texts (GPL, LGPL, Apache, ...) are in "
    "/usr/share/common-licenses/. Open console (System tab) to read them.\n"
    "\n"
    "Raspberry Pi boot firmware: see \"Raspberry Pi boot firmware\".\n"
    "Wi-Fi / Bluetooth firmware (CYW43439): redistributed under the Cypress / Synaptics "
    "binary licences; see the copyright files of the firmware packages in /usr/share/doc/.\n";

static const char about_data[] =
    "Weather (Widget strip):\n"
    "  Weather data by Open-Meteo.com - https://open-meteo.com/\n"
    "  Licensed under CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/).\n"
    "  Values are shown as received; the icon is chosen from the WMO weather code.\n"
    "\n"
    "News (Widget strip): headlines from the feeds chosen on the widget.\n"
    "  NHK News RSS - for personal use only (NHK terms).\n"
    "  BBC News - https://www.bbc.co.uk/news (BBC terms of use, RSS feeds).\n"
    "\n"
    "Japanese text on the news strip is drawn with a font installed in the OS "
    "(IPA Gothic or Noto Sans CJK); the font files are not part of this program.\n"
    "\n"
    "Pictures: the background and the icons are drawn by this program.\n";

typedef struct {
    const char *title;
    const char *text;
} section_t;

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define SECTION_MAX 16

static section_t sections[SECTION_MAX];
static int section_count;

static lv_obj_t *screen, *body_label, *body_view, *list;
static lv_obj_t *list_buttons[SECTION_MAX];
static void (*style_btn)(lv_obj_t *);

static void show_section(int i)
{
    if (i < 0 || i >= section_count)
        return;
    lv_label_set_text_static(body_label, sections[i].text);
    lv_obj_scroll_to_y(body_view, 0, LV_ANIM_OFF);
    for (int k = 0; k < section_count; k++)
        lv_obj_set_state(list_buttons[k], LV_STATE_CHECKED, k == i);
}

static void section_cb(lv_event_t *e)
{
    show_section((int)(intptr_t)lv_event_get_user_data(e));
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_set_hidden(screen, true);
}

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, s);
    return l;
}

/* 左：技適の表示。マーク（白地に黒。様式の色は「適宜」で、容易に識別できること）、記号 R（四角囲み）と番号 */
static void create_giteki(lv_obj_t *parent)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, 640, LV_PCT(100));
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 10, 0);
    lv_obj_set_scrollable(card, false);

    label(card, &lv_font_montserrat_20, lv_palette_main(LV_PALETTE_GREY), "Japan radio law (Giteki)");

    lv_obj_t *row = box(card);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 20, 0);

    /* マークは白い板の上に黒で描く（地の色に左右されず、はっきり見えるように） */
    lv_obj_t *plate = lv_obj_create(row);
    lv_obj_set_size(plate, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(plate, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(plate, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(plate, 0, 0);
    lv_obj_set_style_radius(plate, 8, 0);
    lv_obj_set_style_pad_all(plate, 12, 0);
    lv_obj_set_flex_flow(plate, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(plate, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(plate, 16, 0);
    lv_obj_set_scrollable(plate, false);
    icon_create(plate, icon_giteki(GITEKI_MARK_PX), lv_color_black());

    lv_obj_t *r = label(plate, &lv_font_montserrat_40, lv_color_black(), "R");
    lv_obj_set_style_border_width(r, 3, 0);
    lv_obj_set_style_border_color(r, lv_color_black(), 0);
    lv_obj_set_style_pad_hor(r, 8, 0);
    lv_obj_set_style_pad_ver(r, 0, 0);
    label(plate, &lv_font_montserrat_40, lv_color_black(), GITEKI_NUMBER);

    lv_obj_t *note = label(card, &lv_font_montserrat_20, lv_color_white(),
                           "Contains a certified radio module:\n"
                           "Raspberry Pi Compute Module 0 (Wi-Fi / Bluetooth)");
    lv_obj_set_width(note, LV_PCT(100));
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
#if !GITEKI_CONFIRMED
    lv_obj_t *warn = label(card, &lv_font_montserrat_20, lv_palette_main(LV_PALETTE_AMBER),
                           LV_SYMBOL_WARNING "  PROVISIONAL: the marking on the module and the "
                           "antenna (ED-ANT-C) have not been checked yet.");
    lv_obj_set_width(warn, LV_PCT(100));
    lv_label_set_long_mode(warn, LV_LABEL_LONG_MODE_WRAP);
#endif
}

void about_create(void (*style_button)(lv_obj_t *button))
{
    style_btn = style_button;

    section_count = 0;
    sections[section_count++] = (section_t){ "About SKJAR", about_skjar };
    sections[section_count++] = (section_t){ "Data and fonts", about_data };
    sections[section_count++] = (section_t){ "Operating system", about_os };
    for (size_t i = 0; i < COUNT(license_texts) && section_count < SECTION_MAX; i++)
        sections[section_count++] = (section_t){ license_texts[i][0], license_texts[i][1] };

    screen = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x15181D), 0);
    lv_obj_set_style_pad_all(screen, 12, 0);
    lv_obj_set_style_pad_column(screen, 16, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_ROW);
    lv_obj_set_clickable(screen, true);     /* 下の画面に指を通さない */
    lv_obj_set_scrollable(screen, false);

    create_giteki(screen);

    /* 中：項目の一覧（縦に並べ、はみ出したら指で送る） */
    list = lv_obj_create(screen);
    lv_obj_set_size(list, 380, LV_PCT(100));
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    label(list, &lv_font_montserrat_20, lv_palette_main(LV_PALETTE_GREY), "Licenses and credits");
    for (int i = 0; i < section_count; i++) {
        lv_obj_t *b = lv_button_create(list);
        lv_obj_set_size(b, LV_PCT(100), 52);
        lv_obj_add_event_cb(b, section_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        if (style_btn)
            style_btn(b);
        /* 色は about_set_look で付ける（テーマの初期値の CHECKED は赤みがかるので、直に付ける） */
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_t *l = label(b, &lv_font_montserrat_20, lv_color_white(), sections[i].title);
        lv_obj_set_width(l, LV_PCT(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        list_buttons[i] = b;
    }

    /* 右：本文と、閉じるボタン */
    lv_obj_t *right = box(screen);
    lv_obj_set_height(right, LV_PCT(100));
    lv_obj_set_flex_grow(right, 1);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 10, 0);

    lv_obj_t *head = box(right);
    lv_obj_set_size(head, LV_PCT(100), 64);
    lv_obj_t *close = lv_button_create(head);
    lv_obj_set_size(close, 200, 64);
    lv_obj_align(close, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(close, close_cb, LV_EVENT_CLICKED, NULL);
    if (style_btn)
        style_btn(close);
    lv_obj_t *cl = label(close, &lv_font_montserrat_28, lv_color_white(), LV_SYMBOL_CLOSE "  Close");
    lv_obj_center(cl);
    lv_obj_t *hint = label(head, &lv_font_montserrat_14, lv_palette_main(LV_PALETTE_GREY),
                           "Open with  System > Regulatory & licenses");
    lv_obj_align(hint, LV_ALIGN_LEFT_MID, 0, 0);

    body_view = lv_obj_create(right);
    lv_obj_set_width(body_view, LV_PCT(100));
    lv_obj_set_flex_grow(body_view, 1);
    lv_obj_set_scroll_dir(body_view, LV_DIR_VER);
    body_label = label(body_view, &lv_font_montserrat_20, lv_color_white(), "");
    lv_obj_set_width(body_label, LV_PCT(100));
    lv_label_set_long_mode(body_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_line_space(body_label, 4, 0);

    show_section(0);
    lv_obj_set_hidden(screen, true);
}

/* 項目のボタンは色を直に付けているので、見た目に合わせて塗り直す。選んでいない項目は地味な色、選んでいる
 * 項目は青（スキンでは、スキンの一覧の色。字が白いので、選んでいる項目も明るい色にはしない） */
void about_set_look(look_t look)
{
    if (!screen)
        return;
    const skin_colors_t *skin = skin_colors(look);
    lv_obj_set_style_bg_color(screen, lv_color_hex(skin ? skin->ground : 0x15181D), 0);
    for (int i = 0; i < section_count; i++) {
        lv_obj_t *b = list_buttons[i];
        lv_obj_set_style_bg_color(b, lv_color_hex(skin ? skin->list_top : 0x3A3F47), 0);
        lv_obj_set_style_bg_color(b, skin ? lv_color_hex(skin->list_sel_top) : lv_palette_main(LV_PALETTE_BLUE),
                                  LV_STATE_CHECKED);
        if (skin) {
            lv_obj_set_style_bg_grad_color(b, lv_color_hex(skin->list_bottom), 0);
            lv_obj_set_style_bg_grad_color(b, lv_color_hex(skin->list_sel_bottom), LV_STATE_CHECKED);
            lv_obj_set_style_border_color(b, lv_color_hex(skin->list_border), 0);
        } else {
            lv_obj_remove_local_style_prop(b, LV_STYLE_BG_GRAD_COLOR, 0);
            lv_obj_remove_local_style_prop(b, LV_STYLE_BG_GRAD_COLOR, LV_STATE_CHECKED);
            lv_obj_remove_local_style_prop(b, LV_STYLE_BORDER_COLOR, 0);
        }
    }
}

void about_open(void)
{
    if (!screen)
        return;
    lv_obj_move_foreground(screen);
    lv_obj_set_hidden(screen, false);
}

bool about_is_open(void)
{
    return screen && !lv_obj_is_hidden(screen);
}
