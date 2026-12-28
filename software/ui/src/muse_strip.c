#include "muse_strip.h"

#include <stdio.h>
#include <string.h>

#include "../../apps/muse/src/muse_link.h"
#include "../../apps/muse/src/muse_view.h"
#include "../../apps/muse/src/voice.h"
#include "fonts.h"
#include "icons.h"

#define PAGE_W      1920
#define BUTTON_Y    8
#define GAP         12
#define TEXT_X      290
#define OPEN_W      200
#define OPTIONS_MAX 4           /* 帯に出す選択肢の数。これより多いか、長いときは、アプリで */
#define OPTIONS_W   1000
#define NOTICE_MS   4000
#define POLL_MS     20

#define COLOR_ON    lv_color_hex(0x1877F2)
#define COLOR_AWAY  lv_color_hex(0xD9534F)

static muse_strip_hooks_t hooks;
static lv_obj_t *icon, *btn_talk, *btn_stop, *btn_open, *lbl_text;
static lv_obj_t *btn_option[OPTIONS_MAX];
static lv_timer_t *timer;

static bool online, working, talking, hearing, away, holding;
static bool fresh;                      /* 開いてから届いた返事（前の会話の最後の返事は、薄く出す） */
static bool new_block;
static int seconds;
static char offline[160], request[200], status[160], notice[160];
static char answer[1200];               /* 返事の出だし。1 行にして出す */
static bool answer_long;                /* answer に入りきらなかった */
static char option[OPTIONS_MAX][200];
static int option_count;                /* 0 なら、選択肢はない。−1 なら、帯に収まらない */
static uint32_t notice_ms;

/* ---- 表示 ---- */

/* 入る分だけ写す。字の途中では切らない */
static bool copy_cut(char *out, size_t size, const char *text)
{
    size_t len = strlen(text), n = len < size - 1 ? len : size - 1;
    if (n < len)
        while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80)
            n--;
    memcpy(out, text, n);
    out[n] = '\0';
    return n == len;
}

/* 1 行にする。改行と続く空白は 1 つの空白に、Markdown の強調と見出しの印は除く */
static void flat(char *out, size_t size, const char *s)
{
    size_t n = 0;
    bool head = true;
    for (; *s && n + 1 < size; s++) {
        if (*s == '\n' || *s == ' ' || *s == '\t') {
            head = head || *s == '\n';
            if (n > 0 && out[n - 1] != ' ')
                out[n++] = ' ';
            continue;
        }
        if (*s == '`' || (*s == '*' && s[1] == '*') || (*s == '*' && s > answer && s[-1] == '*') || (head && *s == '#'))
            continue;
        head = false;
        out[n++] = *s;
    }
    out[n] = '\0';
}

static int text_width(const char *text, const lv_font_t *font)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0)
        lv_label_set_text(label, text);
}

static void show(void)
{
    if (!lbl_text)
        return;
    char line[1200];
    bool dim = true, is_answer = false;
    if (talking) {
        dim = false;
        if (away)
            snprintf(line, sizeof line, "離すと、送らずにやめる");
        else if (!hearing)
            snprintf(line, sizeof line, "マイクを開いています");
        else
            snprintf(line, sizeof line, "聞いています  %d:%02d    離すと送る", seconds / 60, seconds % 60);
    } else if (notice[0]) {
        snprintf(line, sizeof line, "%s", notice);
    } else if (answer[0]) {
        flat(line, sizeof line, answer);
        dim = !fresh;
        is_answer = true;
    } else if (working) {
        char asked[200];
        flat(asked, sizeof asked, request);
        snprintf(line, sizeof line, "%s%s%s", asked, asked[0] ? "    " : "", status);
    } else if (!online) {
        snprintf(line, sizeof line, "%s", offline);
    } else {
        snprintf(line, sizeof line, "押したまま、話しかけてください");
    }

    /* 右から：開く、選択肢 */
    int right = PAGE_W - 16 - (btn_open ? OPEN_W + GAP : 0);
    bool choose = option_count > 0 && !talking && !working;
    for (int i = OPTIONS_MAX - 1; i >= 0; i--) {
        bool on = choose && i < option_count;
        lv_obj_set_hidden(btn_option[i], !on);
        if (on) {
            right -= lv_obj_get_style_width(btn_option[i], 0);
            lv_obj_set_x(btn_option[i], right);
            right -= GAP;
        }
    }
    int width = right - GAP - TEXT_X;
    lv_obj_set_width(lbl_text, width);
    set_text(lbl_text, line);
    lv_obj_set_style_text_opa(lbl_text, dim ? LV_OPA_60 : LV_OPA_COVER, 0);

    bool more = is_answer && !working && (answer_long || option_count < 0 || text_width(line, hooks.font) > width);
    if (btn_open)
        set_text(lv_obj_get_child(btn_open, 0), more ? "続きを開く" : "開く");

    lv_obj_set_hidden(btn_stop, !working || talking);
    lv_obj_set_hidden(btn_talk, working && !talking);
    lv_obj_set_style_opa(btn_talk, online ? LV_OPA_COVER : LV_OPA_40, 0);
    if (talking)
        lv_obj_set_style_bg_color(btn_talk, away ? COLOR_AWAY : COLOR_ON, LV_STATE_PRESSED);
    else
        lv_obj_remove_local_style_prop(btn_talk, LV_STYLE_BG_COLOR, LV_STATE_PRESSED);
    lv_obj_set_style_image_recolor(icon, talking || working ? COLOR_ON : lv_color_white(), 0);
}

static void clear_turn(void)
{
    request[0] = status[0] = notice[0] = answer[0] = '\0';
    answer_long = new_block = false;
    option_count = 0;
    fresh = true;
}

static void add_answer(const char *text)
{
    size_t n = strlen(answer);
    if (new_block && n > 0 && n + 1 < sizeof answer) {
        answer[n++] = '\n';
        answer[n] = '\0';
    }
    new_block = false;
    if (!answer_long)
        answer_long = !copy_cut(answer + n, sizeof answer - n, text);
}

/* ---- つなぐ側（muse_link.c、voice.c）からの出来事。形は apps/muse/src/muse_view.h ---- */

void muse_view_online(bool on, const char *reason)
{
    online = on;
    copy_cut(offline, sizeof offline, reason);
    show();
}

void muse_view_turn_start(const char *text)
{
    clear_turn();
    working = true;
    copy_cut(request, sizeof request, text);
    show();
}

void muse_view_incoming(const char *text)
{
    muse_view_turn_start(text);
}

void muse_view_request(const char *text)
{
    copy_cut(request, sizeof request, text);
    show();
}

void muse_view_status(const char *text)
{
    copy_cut(status, sizeof status, text);
    show();
}

void muse_view_text(const char *delta)
{
    add_answer(delta);
    show();
}

void muse_view_text_end(void)
{
    new_block = true;
}

void muse_view_text_clear(void)
{
    answer[0] = '\0';
    answer_long = new_block = false;
}

void muse_view_turn_end(road_state_t state, const char *text)
{
    working = false;
    if (state == ROAD_FAILED && text && *text) {
        answer[0] = '\0';
        answer_long = new_block = false;
        add_answer(text);
    }
    show();
}

/* 前の会話は、新しいほうから届く。最後の返事だけを出しておく */
void muse_view_past(const char *asked, const char *text, bool spoken)
{
    (void)asked;
    (void)spoken;
    if (answer[0] || working || fresh || !*text)
        return;
    const char *last = strrchr(text, '\x1e');
    add_answer(last ? last + 1 : text);
    show();
}

void muse_view_older(older_t state)
{
    (void)state;
}

/* 帯は、いつもメインの会話 */
void muse_view_chat(int number)
{
    (void)number;
}

void muse_view_chats(const char *sides)
{
    (void)sides;
}

void muse_view_spoken(void)
{
}

void muse_view_options(const char *labels)
{
    option_count = 0;
    int total = 0;
    for (const char *s = labels; *s && option_count >= 0;) {
        size_t n = strcspn(s, "\x1e");
        if (option_count == OPTIONS_MAX || n >= sizeof option[0]) {
            option_count = -1;
            break;
        }
        char *out = option[option_count];
        memcpy(out, s, n);
        out[n] = '\0';
        int width = LV_MAX(110, text_width(out, hooks.font) + 48);
        total += width + GAP;
        if (total > OPTIONS_W || strchr(out, '\n')) {
            option_count = -1;
            break;
        }
        lv_obj_set_width(btn_option[option_count], width);
        lv_label_set_text(lv_obj_get_child(btn_option[option_count], 0), out);
        option_count++;
        s += n;
        if (*s)
            s++;
    }
    show();
}

void muse_view_talk(bool on, bool hears, float level, int secs)
{
    (void)level;
    if (on && !talking)
        notice[0] = '\0';
    talking = on;
    hearing = hears;
    seconds = secs;
    show();
}

void muse_view_notice(const char *text)
{
    copy_cut(notice, sizeof notice, text);
    notice_ms = lv_tick_get();
    show();
}

/* ---- 指 ---- */

static void talk_hold(bool down, bool inside)
{
    if (down && !holding) {
        holding = true;
        away = false;
        voice_start();
    } else if (down) {
        away = !inside;
        show();
    } else if (holding) {
        holding = away = false;
        voice_end(inside);
        show();
    }
}

static void stop(void)
{
    muse_link_interrupt();
}

static void open_app(void)
{
    if (hooks.open_app)
        hooks.open_app();
}

static void choose(int i)
{
    if (i >= option_count)
        return;
    char text[sizeof option[0]];
    memcpy(text, option[i], sizeof text);   /* 送ると、選択肢は消える */
    if (!muse_link_send(text))
        muse_view_notice("まだつながっていないので、送れません");
}

static void choose_0(void) { choose(0); }
static void choose_1(void) { choose(1); }
static void choose_2(void) { choose(2); }
static void choose_3(void) { choose(3); }

/* ---- 作る ---- */

static void poll(lv_timer_t *t)
{
    (void)t;
    muse_link_poll();
    voice_poll();
    if (notice[0] && lv_tick_elaps(notice_ms) >= NOTICE_MS) {
        notice[0] = '\0';
        show();
    }
}

static lv_obj_t *place(lv_obj_t *button, int x)
{
    lv_obj_set_pos(button, x, BUTTON_Y);
    lv_obj_set_style_text_font(lv_obj_get_child(button, 0), hooks.font, 0);
    return button;
}

void muse_strip_create(lv_obj_t *page, const muse_strip_hooks_t *h)
{
    hooks = *h;
    if (!hooks.font)
        hooks.font = &ui_font_28;
    icon = icon_create(page, icon_muse(60), lv_color_white());
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 24, 0);
    btn_talk = place(hooks.hold_button(page, "話す", 160, talk_hold), 108);
    btn_stop = place(hooks.button(page, "止める", 160, stop), 108);
    if (hooks.open_app)
        btn_open = place(hooks.button(page, "開く", OPEN_W, open_app), PAGE_W - 16 - OPEN_W);
    static void (*const chosen[OPTIONS_MAX])(void) = { choose_0, choose_1, choose_2, choose_3 };
    for (int i = 0; i < OPTIONS_MAX; i++)
        btn_option[i] = place(hooks.button(page, "", 110, chosen[i]), 0);

    lbl_text = lv_label_create(page);
    lv_obj_set_style_text_font(lbl_text, hooks.font, 0);
    lv_obj_set_style_text_color(lbl_text, lv_color_white(), 0);
    lv_label_set_long_mode(lbl_text, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(lbl_text, lv_font_get_line_height(hooks.font));
    lv_obj_align(lbl_text, LV_ALIGN_LEFT_MID, TEXT_X, 0);
    snprintf(offline, sizeof offline, "Muse につなぐプログラムが入っていません");
    show();
}

void muse_strip_enable(bool on)
{
    if (!hooks.bridge || on == (timer != NULL))
        return;
    if (on) {
        clear_turn();
        fresh = working = false;
        muse_link_open(hooks.bridge);
        timer = lv_timer_create(poll, POLL_MS, NULL);
    } else {
        lv_timer_delete(timer);
        timer = NULL;
        voice_close();
        muse_link_close();
        holding = working = online = false;
        show();
    }
}
