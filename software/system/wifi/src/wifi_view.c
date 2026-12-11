/*
 * skjar-wifi の画面。1920 × 480 の横長。
 *   左：いまの接続（SSID、IP アドレス）、状態の 1 行、ボタン（Connect、Password、Forget、Rescan）
 *   右：見えている Wi-Fi の一覧（つながっているもの、電波の強い順）とキーの説明
 *   パスワードを打つときは、一覧の上に入力の箱を重ねる（物理キーで打つ）
 *
 * キー：↑ ↓ で選ぶ。Enter でつなぐ（パスワードが要って保存していなければ、パスワードの箱を出す）。
 *       P でパスワードを打ってつなぐ（保存したパスワードを替えるときも）。Backspace か F を 2 回（3 秒以内）で
 *       保存した接続を消す。R で探し直す。Esc で終わる。
 *       パスワードの箱：文字を打つ、Backspace で 1 文字消す、Tab で見せる・隠す、Enter でつなぐ、Esc でやめる。
 *
 * 見た目は、タッチ UI の System タブの Look に合わせる（起動したときの ui.conf の look。動いている間は変えない）。
 * Plain はこれまでの色のまま。Glass は背景の絵（オーロラ）を出し、一覧の行とボタンを半透明にする。
 * Steam、Sport、Cyber、Term は、UI と同じスキン（skin.h）と背景の絵、Term はドットの字（fonts.h）。
 * スキンの間は、ボタンはスキンの「押すと動くボタン」の顔、一覧の行はスキンの一覧の色で、選んでいる行は
 * 縁（skin_colors_t の focus）で見せる（行の字の色は変えない）。電波の強さ、つながっている印、状態の 1 行の
 * 赤・黄・緑は、意味のある色なので、どの見た目でも同じ。
 */
#include "wifi_view.h"

#include <stdio.h>
#include <string.h>

#include "fonts.h"
#include "keys_source.h"
#include "skin.h"
#include "wifi.h"

#define SCREEN_W    1920
#define SCREEN_H    480

#define LEFT_X      100
#define LEFT_W      600
#define LIST_X      760
#define LIST_W      1120
#define LIST_Y      92
#define LIST_H      300

#define FORGET_CONFIRM_MS 3000
#define STATUS_MS   6000
#define AUTO_REFRESH_MS 20000
#define PW_MAX      64

#define COLOR_BG        lv_color_hex(0x111418)
#define COLOR_PANEL     lv_color_hex(0x1A1F26)
#define COLOR_BUTTON    lv_color_hex(0x2A313B)
#define COLOR_SELECTED  lv_color_hex(0x34404F)
#define COLOR_RED       lv_color_hex(0xE5484D)
#define COLOR_GREEN     lv_color_hex(0x46A758)
#define COLOR_YELLOW    lv_color_hex(0xF5D90A)
#define COLOR_BLUE      lv_color_hex(0x4C9AFF)
#define COLOR_FAINT     lv_color_hex(0x3A424D)
#define COLOR_DIM_PLAIN lv_color_hex(0x8B949E)

/* Glass の透け具合（UI の Glass と同じくらい） */
#define GLASS_ROW_OPA       120
#define GLASS_SELECTED_OPA  230
#define GLASS_BUTTON_OPA    150

/* 見た目で変わる字の色（pick_colors で決める）：地の字、薄い字、見出し（いまの接続の SSID） */
static lv_color_t color_text, color_dim, color_heading;
#define COLOR_DIM color_dim

static look_t look;
static const skin_colors_t *skin;       /* スキン（Steam、Sport、Cyber、Term）の色。Plain と Glass は NULL */

static void (*quit_cb)(void);

static char sel_ssid[NET_SSID_MAX];     /* 選んでいる Wi-Fi（一覧を読み直しても、同じものを選ぶ） */
static int sel = -1;
static uint32_t forget_until;
static uint32_t status_until;
static uint32_t last_refresh;

static bool pw_open;
static bool pw_show;
static char pw[PW_MAX + 1];
static net_t pw_net;

static lv_obj_t *lbl_ssid, *lbl_detail, *lbl_status;
static lv_obj_t *lbl_connect, *lbl_forget;
static lv_obj_t *list, *lbl_count, *lbl_empty;
static lv_obj_t *rows[NET_MAX];
static int nrows;
static lv_obj_t *pw_box, *pw_title, *pw_field, *pw_hint;

static void refresh_labels(void);

static void pick_colors(look_t l)
{
    look = l;
    skin = skin_colors(l);
    if (skin) {
        color_text = lv_color_hex(skin->text);
        color_dim = lv_color_mix(lv_color_hex(skin->text), lv_color_hex(skin->ground), 150);
        color_heading = lv_color_hex(skin->heading ? skin->heading : skin->text);
    } else {
        color_text = lv_color_white();
        color_dim = COLOR_DIM_PLAIN;
        color_heading = lv_color_white();
    }
}

/* 押している間：地が黒に近いスキン（Cyber、Term）は、明るい色を重ねて光らせる（UI と同じ）。
 * ほかは、テーマの初期値（黒を重ねて暗くする）のまま */
static void press_glow(lv_obj_t *obj)
{
    if (skin && skin->press_opa > 0) {
        lv_obj_set_style_recolor(obj, lv_color_hex(skin->press), LV_STATE_PRESSED);
        lv_obj_set_style_recolor_opa(obj, skin->press_opa, LV_STATE_PRESSED);
    }
}

static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0)
        lv_label_set_text(label, text);
}

static void show_status(const char *text, lv_color_t color)
{
    lv_label_set_text(lbl_status, text);
    lv_obj_set_style_text_color(lbl_status, color, 0);
    status_until = lv_tick_get() + STATUS_MS;
}

static const net_t *selected(void)
{
    const wifi_state_t *s = wifi_state();
    return sel >= 0 && sel < s->n ? &s->nets[sel] : NULL;
}

static void secure_clear(char *p, size_t size)
{
    volatile char *v = p;
    for (size_t i = 0; i < size; i++)
        v[i] = 0;
}

/* ---- 一覧 ---- */

static void select_row(int index);

static void row_clicked(lv_event_t *e)
{
    if (!pw_open)
        select_row((int)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *row_label(lv_obj_t *row, const lv_font_t *font, lv_color_t color, lv_align_t align, int x)
{
    lv_obj_t *l = lv_label_create(row);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_align(l, align, x, 0);
    return l;
}

static lv_color_t signal_color(int signal)
{
    int bars = nmparse_bars(signal);
    return bars >= 3 ? COLOR_GREEN : bars == 2 ? COLOR_YELLOW : COLOR_RED;
}

/* 一覧の行。行はボタンなので、スキンの間は「押すと動くボタン」の顔が付く：色をスキンの一覧の色に替える */
static void style_row(lv_obj_t *row)
{
    lv_obj_set_style_shadow_width(row, 0, 0);
    if (skin) {
        lv_obj_set_style_bg_color(row, lv_color_hex(skin->list_top), 0);
        lv_obj_set_style_bg_grad_color(row, lv_color_hex(skin->list_bottom), 0);
        lv_obj_set_style_border_color(row, lv_color_hex(skin->list_border), 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(skin->chip), LV_STATE_CHECKED);
        lv_obj_set_style_bg_grad_color(row, lv_color_hex(skin->chip), LV_STATE_CHECKED);
        lv_obj_set_style_border_color(row, lv_color_hex(skin->focus), LV_STATE_CHECKED);
        lv_obj_set_style_border_width(row, 3, LV_STATE_CHECKED);
        lv_obj_set_style_text_color(row, color_text, 0);
        press_glow(row);
        return;
    }
    lv_obj_set_style_bg_color(row, COLOR_PANEL, 0);
    lv_obj_set_style_bg_color(row, COLOR_SELECTED, LV_STATE_CHECKED);
    lv_obj_set_style_border_color(row, COLOR_BLUE, LV_STATE_CHECKED);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_border_width(row, 5, LV_STATE_CHECKED);
    lv_obj_set_style_radius(row, 6, 0);
    if (look == LOOK_GLASS) {
        lv_obj_set_style_bg_opa(row, GLASS_ROW_OPA, 0);
        lv_obj_set_style_bg_opa(row, GLASS_SELECTED_OPA, LV_STATE_CHECKED);
    }
}

static void rebuild_list(void)
{
    const wifi_state_t *s = wifi_state();
    lv_obj_clean(list);
    nrows = s->n;
    for (int i = 0; i < nrows; i++) {
        const net_t *n = &s->nets[i];
        lv_obj_t *row = lv_button_create(list);
        lv_obj_set_size(row, lv_pct(100), 54);
        style_row(row);
        lv_obj_set_style_pad_hor(row, 16, 0);
        lv_obj_add_event_cb(row, row_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        if (n->in_use)
            lv_label_set_text(row_label(row, &ui_font_20, COLOR_GREEN, LV_ALIGN_LEFT_MID, 0), LV_SYMBOL_OK);
        lv_obj_t *t = row_label(row, &ui_font_20, color_text, LV_ALIGN_LEFT_MID, 36);
        lv_obj_set_width(t, LIST_W - 520);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(t, n->ssid);

        if (n->profile[0])
            lv_label_set_text(row_label(row, &ui_font_14, skin ? color_text : COLOR_BLUE, LV_ALIGN_RIGHT_MID, -330), "Saved");
        lv_label_set_text(row_label(row, &ui_font_14, n->security[0] ? COLOR_DIM : COLOR_YELLOW,
                                    LV_ALIGN_RIGHT_MID, -140),
                          n->security[0] ? n->security : "Open");
        char sig[32];
        snprintf(sig, sizeof sig, LV_SYMBOL_WIFI " %3d%%", n->signal);
        lv_label_set_text(row_label(row, &ui_font_20, signal_color(n->signal), LV_ALIGN_RIGHT_MID, 0), sig);
        rows[i] = row;
    }
    char text[64];
    snprintf(text, sizeof text, nrows == 1 ? "%d network" : "%d networks", nrows);
    lv_label_set_text(lbl_count, text);
    lv_obj_set_hidden(lbl_empty, nrows > 0);
}

static void select_row(int index)
{
    if (index >= nrows)
        index = nrows - 1;
    if (index < 0)
        index = nrows > 0 ? 0 : -1;
    if (sel >= 0 && sel < nrows)
        lv_obj_remove_state(rows[sel], LV_STATE_CHECKED);
    if (index != sel)
        forget_until = 0;
    sel = index;
    sel_ssid[0] = '\0';
    if (sel >= 0) {
        lv_obj_add_state(rows[sel], LV_STATE_CHECKED);
        lv_obj_scroll_to_view(rows[sel], LV_ANIM_OFF);
        snprintf(sel_ssid, sizeof sel_ssid, "%s", wifi_state()->nets[sel].ssid);
    }
    refresh_labels();
}

/* 読み直した一覧を出す。前に選んでいたものを選び直す（なければ先頭） */
static void show_list(void)
{
    char keep[NET_SSID_MAX];
    snprintf(keep, sizeof keep, "%s", sel_ssid);
    sel = -1;
    rebuild_list();
    int pick = 0;
    const wifi_state_t *s = wifi_state();
    for (int i = 0; i < s->n; i++)
        if (keep[0] && strcmp(s->nets[i].ssid, keep) == 0)
            pick = i;
    select_row(pick);
    last_refresh = lv_tick_get();
}

/* ---- パスワード ---- */

static void pw_refresh(void)
{
    char shown[PW_MAX * 3 + 8];
    size_t len = strlen(pw);
    if (pw_show) {
        snprintf(shown, sizeof shown, "%s_", pw);
    } else {
        size_t w = 0;
        for (size_t i = 0; i < len && w + 4 < sizeof shown; i++) {
            memcpy(shown + w, "\xE2\x80\xA2", 3);     /* • */
            w += 3;
        }
        shown[w++] = '_';
        shown[w] = '\0';
    }
    lv_label_set_text(pw_field, shown);
    char hint[200];
    snprintf(hint, sizeof hint, "%u characters (8 to 63)        Enter  connect        Tab  %s        Esc  cancel",
             (unsigned)len, pw_show ? "hide" : "show");
    lv_label_set_text(pw_hint, hint);
}

static void pw_begin(const net_t *n)
{
    pw_net = *n;
    pw_open = true;
    pw_show = false;
    secure_clear(pw, sizeof pw);
    char title[NET_SSID_MAX + 40];
    snprintf(title, sizeof title, "Password for %s", n->ssid);
    lv_label_set_text(pw_title, title);
    pw_refresh();
    lv_obj_set_hidden(pw_box, false);
    refresh_labels();
}

static void pw_end(void)
{
    pw_open = false;
    secure_clear(pw, sizeof pw);
    lv_label_set_text(pw_field, "");
    lv_obj_set_hidden(pw_box, true);
    refresh_labels();
}

static void pw_key(uint32_t key)
{
    size_t len = strlen(pw);
    if (key == KEYS_ESC) {
        pw_end();
    } else if (key == KEYS_ENTER) {
        if (!nmparse_psk_ok(pw)) {
            show_status("A Wi-Fi password is 8 to 63 characters", COLOR_RED);
            return;
        }
        if (wifi_connect(&pw_net, pw))
            pw_end();
    } else if (key == KEYS_BACKSPACE) {
        if (len > 0)
            pw[len - 1] = '\0';
        pw_refresh();
    } else if (key == KEYS_TAB) {
        pw_show = !pw_show;
        pw_refresh();
    } else if (key >= 0x20 && key <= 0x7E && len < PW_MAX) {
        pw[len] = (char)key;
        pw[len + 1] = '\0';
        pw_refresh();
    }
}

/* ---- 操作 ---- */

static void connect_selected(bool ask_password)
{
    const net_t *n = selected();
    if (!n || wifi_busy())
        return;
    if (ask_password) {
        if (!n->security[0]) {
            show_status("This network has no password", COLOR_DIM);
            return;
        }
        pw_begin(n);
        return;
    }
    if (n->in_use) {
        show_status("Already connected", COLOR_DIM);
        return;
    }
    if (n->security[0] && !n->profile[0]) {
        pw_begin(n);
        return;
    }
    wifi_connect(n, NULL);
    refresh_labels();
}

static void forget_selected(void)
{
    const net_t *n = selected();
    if (!n || wifi_busy())
        return;
    if (!n->profile[0]) {
        show_status("This network is not saved", COLOR_DIM);
        return;
    }
    uint32_t now = lv_tick_get();
    if (!forget_until || (int32_t)(now - forget_until) > 0) {
        forget_until = now + FORGET_CONFIRM_MS;
        char text[NET_SSID_MAX + 120];
        snprintf(text, sizeof text, n->in_use ? "Press again to forget %s (this disconnects)"
                                              : "Press again to forget %s", n->ssid);
        show_status(text, COLOR_YELLOW);
        refresh_labels();
        return;
    }
    forget_until = 0;
    wifi_forget(n);
    refresh_labels();
}

static void on_key(uint32_t key)
{
    if (pw_open) {
        pw_key(key);
        return;
    }
    switch (key) {
    case KEYS_UP:
    case KEYS_LEFT:
        if (sel > 0)
            select_row(sel - 1);
        break;
    case KEYS_DOWN:
    case KEYS_RIGHT:
        if (sel + 1 < nrows)
            select_row(sel + 1);
        break;
    case KEYS_ENTER:
    case 'c':
    case 'C':
        connect_selected(false);
        break;
    case 'p':
    case 'P':
        connect_selected(true);
        break;
    case KEYS_BACKSPACE:
    case 'f':
    case 'F':
        forget_selected();
        break;
    case 'r':
    case 'R':
        if (wifi_refresh(true))
            refresh_labels();
        break;
    case KEYS_ESC:
        wifi_shutdown();
        if (quit_cb)
            quit_cb();
        break;
    default:
        break;
    }
}

void wifi_view_key(uint32_t key)
{
    on_key(key);
}

bool wifi_view_idle(void)
{
    return !wifi_busy();
}

/* ---- 表示 ---- */

static void refresh_labels(void)
{
    const wifi_state_t *s = wifi_state();
    const net_t *cur = NULL;
    for (int i = 0; i < s->n; i++)
        if (s->nets[i].in_use)
            cur = &s->nets[i];
    if (!s->has_device) {
        set_text(lbl_ssid, "No Wi-Fi");
        set_text(lbl_detail, "");
    } else if (cur || s->connection[0]) {
        set_text(lbl_ssid, cur ? cur->ssid : s->connection);
        char text[200];
        snprintf(text, sizeof text, "%s    %s", s->ip[0] ? s->ip : "No IP address yet", s->dev);
        set_text(lbl_detail, text);
    } else {
        set_text(lbl_ssid, "Not connected");
        set_text(lbl_detail, s->dev);
    }

    if (wifi_busy()) {
        static const char *const dots[] = { "", ".", "..", "..." };
        char text[260];
        snprintf(text, sizeof text, "%s%s", wifi_busy_what(), dots[(lv_tick_get() / 400) % 4]);
        set_text(lbl_status, text);
        lv_obj_set_style_text_color(lbl_status, COLOR_YELLOW, 0);
        status_until = 0;
    }

    const net_t *n = selected();
    bool confirm = forget_until && (int32_t)(lv_tick_get() - forget_until) <= 0;
    set_text(lbl_connect, n && n->in_use ? LV_SYMBOL_OK "  Connected" : LV_SYMBOL_OK "  Connect");
    set_text(lbl_forget, confirm ? "Forget?" : LV_SYMBOL_TRASH "  Forget");
}

void wifi_view_poll(void)
{
    keys_source_poll();
    wifi_event_t ev = wifi_poll();
    char text[400];
    switch (ev) {
    case WIFI_EV_REFRESHED:
        show_list();
        lv_label_set_text(lbl_status, "");
        break;
    case WIFI_EV_CONNECTED: {
        const wifi_state_t *s = wifi_state();
        show_list();
        snprintf(text, sizeof text, "Connected to %s%s%s", s->connection, s->ip[0] ? "  " : "", s->ip);
        for (int i = 0; i < s->n; i++)
            if (s->nets[i].in_use)
                snprintf(text, sizeof text, "Connected to %s%s%s", s->nets[i].ssid, s->ip[0] ? "  " : "", s->ip);
        show_status(text, COLOR_GREEN);
        break;
    }
    case WIFI_EV_FORGOTTEN:
        show_list();
        show_status("Forgotten", COLOR_DIM);
        break;
    case WIFI_EV_FAILED:
        show_list();
        snprintf(text, sizeof text, "%s", wifi_error());
        if (strstr(text, "Secrets were required") || strstr(text, "802-1X") || strstr(text, "password"))
            snprintf(text, sizeof text, "Wrong password? Press P to type it again.");
        else if (strstr(text, "Not authorized") || strstr(text, "Insufficient privileges"))
            snprintf(text, sizeof text, "Not allowed to change Wi-Fi. Run as root: sudo skjar-wifi");
        show_status(text, COLOR_RED);
        break;
    case WIFI_EV_NONE:
        break;
    }
    uint32_t now = lv_tick_get();
    if (status_until && (int32_t)(now - status_until) > 0) {
        status_until = 0;
        lv_label_set_text(lbl_status, "");
    }
    if (forget_until && (int32_t)(now - forget_until) > 0)
        forget_until = 0;
    /* 電波の強さと IP アドレスを、ときどき読み直す（探し直しはしない） */
    if (!wifi_busy() && !pw_open && now - last_refresh > AUTO_REFRESH_MS) {
        last_refresh = now;
        wifi_refresh(false);
    }
    refresh_labels();
}

/* ---- 作る ---- */

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, int x, int y, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, text);
    return l;
}

static void button_cb(lv_event_t *e)
{
    on_key((uint32_t)(uintptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *make_button(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t color, uint32_t key)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)key);
    lv_obj_t *label = lv_label_create(btn);
    lv_obj_set_style_text_font(label, &ui_font_28, 0);
    lv_obj_center(label);
    if (skin) {
        /* スキンの「押すと動くボタン」の顔（地、縁、字、角）のまま */
        press_glow(btn);
        return label;
    }
    lv_obj_set_style_bg_color(btn, color, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    if (look == LOOK_GLASS)
        lv_obj_set_style_bg_opa(btn, GLASS_BUTTON_OPA, 0);
    return label;
}

void wifi_view_create(lv_obj_t *screen, look_t l, void (*quit)(void))
{
    quit_cb = quit;
    pick_colors(l);

    if (!skin)      /* スキンの間は、スキンの地の色 */
        lv_obj_set_style_bg_color(screen, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(screen, false);

    /* 左上：終わるボタンと題 */
    lv_label_set_text(make_button(screen, 16, 16, 60, 60, COLOR_BUTTON, KEYS_ESC), LV_SYMBOL_CLOSE);
    make_label(screen, &ui_font_28, color_text, LEFT_X, 28, LV_SYMBOL_WIFI "  SKJAR Wi-Fi");

    /* いまの接続 */
    make_label(screen, &ui_font_14, COLOR_DIM, LEFT_X, 92, "CURRENT NETWORK");
    lbl_ssid = make_label(screen, &ui_font_40, color_heading, LEFT_X, 112, "");     /* 見出し：Term ではアンバー */
    lv_obj_set_width(lbl_ssid, LEFT_W);
    lv_label_set_long_mode(lbl_ssid, LV_LABEL_LONG_MODE_DOTS);
    lbl_detail = make_label(screen, &ui_font_20, COLOR_DIM, LEFT_X, 166, "");
    lbl_status = make_label(screen, &ui_font_20, COLOR_DIM, LEFT_X, 210, "");
    lv_obj_set_width(lbl_status, LEFT_W);
    lv_label_set_long_mode(lbl_status, LV_LABEL_LONG_MODE_WRAP);

    /* ボタン（2 × 2） */
    const int bw = (LEFT_W - 16) / 2, bh = 64;
    lbl_connect = make_button(screen, LEFT_X, 296, bw, bh, COLOR_BLUE, KEYS_ENTER);
    lv_label_set_text(make_button(screen, LEFT_X + bw + 16, 296, bw, bh, COLOR_BUTTON, 'p'), LV_SYMBOL_KEYBOARD "  Password");
    lbl_forget = make_button(screen, LEFT_X, 376, bw, bh, COLOR_BUTTON, KEYS_BACKSPACE);
    lv_label_set_text(make_button(screen, LEFT_X + bw + 16, 376, bw, bh, COLOR_BUTTON, 'r'), LV_SYMBOL_REFRESH "  Rescan");

    /* 右：一覧 */
    make_label(screen, &ui_font_28, color_text, LIST_X, 28, "Networks");
    lbl_count = make_label(screen, &ui_font_14, COLOR_DIM, LIST_X + 160, 40, "");

    list = lv_obj_create(screen);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, LIST_X, LIST_Y);
    lv_obj_set_size(list, LIST_W, LIST_H);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lbl_empty = make_label(screen, &ui_font_20, COLOR_DIM, LIST_X, LIST_Y + 20, "No networks found yet");

    make_label(screen, &ui_font_14, COLOR_DIM, LIST_X, 406,
               LV_SYMBOL_UP " " LV_SYMBOL_DOWN "  select        Enter  connect        P  type password        "
               "Backspace twice  forget        R  rescan        Esc  quit");

    /* パスワードの箱（一覧の上に重ねる） */
    pw_box = lv_obj_create(screen);
    lv_obj_set_pos(pw_box, LIST_X - 20, 20);
    lv_obj_set_size(pw_box, LIST_W + 40, 440);
    lv_obj_set_style_bg_color(pw_box, skin ? lv_color_hex(skin->panel) : COLOR_PANEL, 0);
    lv_obj_set_style_bg_opa(pw_box, LV_OPA_COVER, 0);      /* 下の一覧が透けないように */
    lv_obj_set_style_border_color(pw_box, skin ? lv_color_hex(skin->focus) : COLOR_BLUE, 0);
    lv_obj_set_style_border_width(pw_box, 2, 0);
    if (!skin)
        lv_obj_set_style_radius(pw_box, 12, 0);
    lv_obj_set_scrollable(pw_box, false);
    pw_title = make_label(pw_box, &ui_font_28, color_text, 20, 20, "");
    lv_obj_set_width(pw_title, LIST_W - 20);
    lv_label_set_long_mode(pw_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t *field_bg = lv_obj_create(pw_box);
    lv_obj_set_pos(field_bg, 20, 110);
    lv_obj_set_size(field_bg, LIST_W - 20, 90);
    lv_obj_set_style_bg_color(field_bg, skin ? lv_color_hex(skin->ground) : COLOR_BG, 0);
    lv_obj_set_style_bg_opa(field_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(field_bg, skin ? lv_color_hex(skin->list_border) : COLOR_FAINT, 0);
    if (!skin)
        lv_obj_set_style_radius(field_bg, 8, 0);
    lv_obj_set_scrollable(field_bg, false);
    pw_field = make_label(field_bg, &ui_font_40, color_text, 0, 0, "");
    lv_obj_align(pw_field, LV_ALIGN_LEFT_MID, 8, 0);
    pw_hint = make_label(pw_box, &ui_font_20, COLOR_DIM, 20, 240, "");
    make_label(pw_box, &ui_font_14, COLOR_DIM, 20, 300,
               "Type with the keyboard. The password is saved by NetworkManager when the connection works.");
    lv_obj_set_hidden(pw_box, true);

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_set_extended(true);
    keys_source_enable(true);

    refresh_labels();
    wifi_refresh(false);
}
