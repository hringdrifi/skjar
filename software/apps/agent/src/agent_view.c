#include "agent_view.h"
#include "agent_ime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "keys_source.h"

#define SCREEN_W        1920
#define SCREEN_H        480
#define SIDE_W          330     /* 左の柱（ボタンと状態） */
#define PAD             12
#define TEXT_PX         24      /* 会話の文字 */
#define SMALL_PX        18      /* 一覧の 2 行目、ツールの行 */
#define FONT_MAX_BYTES  (40u * 1024u * 1024u)

#define ITEMS_MAX       240     /* 会話に並べる部品の上限（超えたら古いものから消す） */
#define TOOLS_MAX       16      /* 終わりを待っているツールの行 */
#define APPROVALS_MAX   8       /* 答えを待っている承認（並んで来ることがある） */
#define SCROLL_STEP     140     /* ↑ ↓ で動かす量 */
#define STREAM_FLUSH_MS 60      /* 届いた文章を画面に出す間隔 */
#define LIST_LIMIT      30
#define NOTE_MAX        (17 * 1024)     /* エラーの説明（ブリッジは 4,000 文字で切る） */

#define COLOR_ACCENT    lv_palette_main(LV_PALETTE_ORANGE)
#define COLOR_DIM       lv_palette_main(LV_PALETTE_GREY)
#define COLOR_BUTTON    lv_palette_darken(LV_PALETTE_GREY, 3)
#define COLOR_PANEL     lv_color_hex(0x1C1C1E)
#define COLOR_SELECTED  lv_color_hex(0x3A2A12)
#define COLOR_ERROR     lv_color_hex(0xFF5252)
#define COLOR_OK        lv_color_hex(0x7BC67B)

typedef enum { PAGE_LIST, PAGE_CHAT } page_t;

typedef struct {
    char id[120];
    lv_obj_t *label;
} tool_ref_t;

typedef struct {
    char id[120];
    char *title;
    char *detail;
    bool can_session;
} approval_t;

static void (*quit_cb)(void);
static char bridge_command[1200];
static const lv_font_t *font_text;
static const lv_font_t *font_small;

static page_t page;
static int agent;                       /* 0：Claude、1：Codex */
static const char *const agent_ids[] = { "claude", "codex" };
static const char *const agent_names[] = { "Claude", "Codex" };
static bool link_ready;

/* 一覧 */
static lv_obj_t *page_list;
static lv_obj_t *btn_agent[2];
static lv_obj_t *lbl_list_status;
static lv_obj_t *lbl_new_hint;
static lv_obj_t *list_box;
static agent_session_t sessions[AGENT_SESSIONS_MAX];
static lv_obj_t *session_rows[AGENT_SESSIONS_MAX];
static int session_count;
static int selected;

/* 会話 */
static lv_obj_t *page_chat;
static lv_obj_t *lbl_chat_agent;
static lv_obj_t *lbl_chat_cwd;
static lv_obj_t *lbl_chat_status;
static lv_obj_t *btn_stop;
static lv_obj_t *transcript;
static lv_obj_t *input;
static int item_count;
static bool in_turn;
static bool opening;
static bool follow = true;              /* 新しい行が出たら、いちばん下まで送る */
static char chat_model[120];

static lv_obj_t *stream_label;          /* 届いている途中の応答 */
static char stream_id[120];
static char *stream_buf;
static size_t stream_len, stream_cap;
static bool stream_dirty;
static uint32_t stream_flush_ms;

static tool_ref_t tools[TOOLS_MAX];

/* 承認 */
static lv_obj_t *approval_box;
static lv_obj_t *lbl_approval_title;
static lv_obj_t *lbl_approval_detail;
static lv_obj_t *btn_approval_session, *btn_allow, *btn_deny;
static approval_t approvals[APPROVALS_MAX];
static int approval_count;

/* ---- フォント ---- */

static const char *const font_candidates[] = {
#if defined(_WIN32)
    "C:\\Windows\\Fonts\\BIZ-UDGothicR.ttc",
    "C:\\Windows\\Fonts\\YuGothM.ttc",
    "C:\\Windows\\Fonts\\meiryo.ttc",
#else
    "/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf",        /* apt install fonts-ipafont-gothic */
    "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",    /* apt install fonts-noto-cjk */
#endif
    NULL
};

/* ファイルを丸ごと読んで、2 つの大きさの Tiny TTF のフォントにする（skjar-ui の widgets.c と同じやり方）。
 * 読んだ中身はフォントが使い続けるので解放しない */
static bool fonts_from_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    bool ok = false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && (unsigned long)size <= FONT_MAX_BYTES) {
        void *data = malloc((size_t)size);
        if (data && fread(data, 1, (size_t)size, f) == (size_t)size) {
            lv_font_t *text = lv_tiny_ttf_create_data(data, (size_t)size, TEXT_PX);
            lv_font_t *small = lv_tiny_ttf_create_data(data, (size_t)size, SMALL_PX);
            if (text && small) {
                /* フォントにない字（LVGL の記号）は Montserrat から */
                text->fallback = &lv_font_montserrat_20;
                small->fallback = &lv_font_montserrat_14;
                font_text = text;
                font_small = small;
                ok = true;
            }
        }
        if (!ok)
            free(data);
    }
    fclose(f);
    return ok;
}

static void load_fonts(const char *path)
{
    font_text = &lv_font_montserrat_20;
    font_small = &lv_font_montserrat_14;
    if (path) {
        if (!fonts_from_file(path))
            fprintf(stderr, "agent: font %s could not be read\n", path);
        return;
    }
    for (int i = 0; font_candidates[i]; i++) {
        if (fonts_from_file(font_candidates[i])) {
            fprintf(stderr, "agent: font %s\n", font_candidates[i]);
            return;
        }
    }
    fprintf(stderr, "agent: no Japanese font found (Japanese text will not show). "
                    "Install fonts-ipafont-gothic or pass --font\n");
}

/* ---- 小物 ---- */

static lv_obj_t *make_box(lv_obj_t *parent)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_scrollable(box, false);
    return box;
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, text);
    return label;
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_style_bg_color(btn, COLOR_BUTTON, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_height(btn, 48);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(btn);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return btn;
}

/* 最後の 1 段（フォルダの名前）。区切りは / と \ のどちらでも */
static const char *base_name(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p; p++)
        if ((*p == '/' || *p == '\\') && p[1])
            base = p + 1;
    return base;
}

static void format_age(int64_t updated_ms, char *out, size_t size)
{
    int64_t age = (int64_t)time(NULL) - updated_ms / 1000;
    if (updated_ms <= 0 || age < 0)
        snprintf(out, size, "-");
    else if (age < 3600)
        snprintf(out, size, "%dm ago", (int)(age / 60));
    else if (age < 86400)
        snprintf(out, size, "%dh ago", (int)(age / 3600));
    else
        snprintf(out, size, "%dd ago", (int)(age / 86400));
}

static void show_page(page_t p)
{
    page = p;
    if (p == PAGE_LIST) {
        lv_obj_set_hidden(page_list, false);
        lv_obj_set_hidden(page_chat, true);
    } else {
        lv_obj_set_hidden(page_list, true);
        lv_obj_set_hidden(page_chat, false);
    }
}

/* ---- 一覧 ---- */

static void list_status(const char *text, bool error)
{
    lv_label_set_text(lbl_list_status, text);
    lv_obj_set_style_text_color(lbl_list_status, error ? COLOR_ERROR : COLOR_DIM, 0);
}

static void update_new_hint(void)
{
    if (session_count > 0 && sessions[selected].cwd[0])
        lv_label_set_text_fmt(lbl_new_hint, "New session opens in:\n%s", base_name(sessions[selected].cwd));
    else
        lv_label_set_text(lbl_new_hint, "New session opens in the\nbridge's folder");
}

static void select_row(int index)
{
    if (session_count == 0)
        return;
    if (index < 0)
        index = 0;
    if (index >= session_count)
        index = session_count - 1;
    if (session_rows[selected])
        lv_obj_set_style_bg_color(session_rows[selected], COLOR_PANEL, 0);
    selected = index;
    lv_obj_set_style_bg_color(session_rows[selected], COLOR_SELECTED, 0);
    lv_obj_scroll_to_view(session_rows[selected], LV_ANIM_OFF);
    update_new_hint();
}

static void request_list(void)
{
    for (int i = 0; i < 2; i++)
        lv_obj_set_style_bg_color(btn_agent[i], i == agent ? COLOR_ACCENT : COLOR_BUTTON, 0);
    if (!link_ready)
        return;
    list_status("Loading...", false);
    agent_link_list(agent_ids[agent], LIST_LIMIT);
}

static void connect_bridge(void);

static void open_session(const char *session, const char *cwd)
{
    if (!link_ready || opening)
        return;
    opening = true;
    list_status("Opening...", false);
    agent_link_open(agent_ids[agent], session, cwd);
}

static void open_selected(void)
{
    if (session_count > 0)
        open_session(sessions[selected].id, NULL);
}

static void open_new(void)
{
    open_session(NULL, session_count > 0 && sessions[selected].cwd[0] ? sessions[selected].cwd : NULL);
}

static void row_clicked(lv_event_t *e)
{
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    if (index == selected)
        open_selected();        /* 選んである行をもう一度叩いたら開く */
    else
        select_row(index);
}

static void agent_clicked(lv_event_t *e)
{
    int which = lv_event_get_target(e) == btn_agent[1] ? 1 : 0;
    if (which != agent) {
        agent = which;
        request_list();
    }
}

static void new_clicked(lv_event_t *e) { (void)e; open_new(); }
static void open_clicked(lv_event_t *e) { (void)e; open_selected(); }
static void quit_clicked(lv_event_t *e) { (void)e; if (quit_cb) quit_cb(); }

static void build_list_page(lv_obj_t *screen)
{
    page_list = make_box(screen);
    lv_obj_set_size(page_list, SCREEN_W, SCREEN_H);

    lv_obj_t *side = make_box(page_list);
    lv_obj_set_size(side, SIDE_W, SCREEN_H);
    lv_obj_set_style_pad_all(side, PAD, 0);
    lv_obj_set_style_pad_row(side, 10, 0);
    lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);

    make_label(side, &lv_font_montserrat_28, lv_color_white(), "SKJAR Agent");

    lv_obj_t *agents = make_box(side);
    lv_obj_set_size(agents, LV_PCT(100), 48);
    lv_obj_set_flex_flow(agents, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(agents, 8, 0);
    for (int i = 0; i < 2; i++) {
        btn_agent[i] = make_button(agents, agent_names[i], agent_clicked);
        lv_obj_set_flex_grow(btn_agent[i], 1);
    }

    lv_obj_t *row = make_box(side);
    lv_obj_set_size(row, LV_PCT(100), 48);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_flex_grow(make_button(row, "Open", open_clicked), 1);
    lv_obj_set_flex_grow(make_button(row, "New", new_clicked), 1);

    lbl_new_hint = make_label(side, font_small, COLOR_DIM, "");
    lv_obj_set_width(lbl_new_hint, LV_PCT(100));
    lv_label_set_long_mode(lbl_new_hint, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(lbl_new_hint, SMALL_PX * 2 + 10);

    lbl_list_status = make_label(side, &lv_font_montserrat_20, COLOR_DIM, "Connecting...");
    lv_obj_set_width(lbl_list_status, LV_PCT(100));
    lv_label_set_long_mode(lbl_list_status, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(lbl_list_status, 1);

    lv_obj_t *hint = make_label(side, &lv_font_montserrat_14, COLOR_DIM,
                                "Up/Down select   Enter open   N new\nTab Claude/Codex   R reload   Esc quit");
    lv_obj_set_width(hint, LV_PCT(100));
    lv_obj_set_width(make_button(side, "Quit", quit_clicked), LV_PCT(100));

    list_box = lv_obj_create(page_list);
    lv_obj_remove_style_all(list_box);
    lv_obj_set_pos(list_box, SIDE_W, 0);
    lv_obj_set_size(list_box, SCREEN_W - SIDE_W, SCREEN_H);
    lv_obj_set_style_pad_all(list_box, PAD, 0);
    lv_obj_set_style_pad_row(list_box, 6, 0);
    lv_obj_set_flex_flow(list_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list_box, LV_DIR_VER);
}

static void on_sessions(const char *agent_id, const agent_session_t *items, int count)
{
    if (strcmp(agent_id, agent_ids[agent]) != 0)
        return;     /* 切り替える前に頼んだ一覧 */
    lv_obj_clean(list_box);
    memset(session_rows, 0, sizeof session_rows);
    session_count = count;
    selected = 0;
    for (int i = 0; i < count; i++) {
        sessions[i] = items[i];
        lv_obj_t *row = lv_obj_create(list_box);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(row, COLOR_PANEL, 0);
        lv_obj_set_style_radius(row, 8, 0);
        lv_obj_set_style_pad_hor(row, 14, 0);
        lv_obj_set_style_pad_ver(row, 8, 0);
        lv_obj_set_style_pad_row(row, 2, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_scrollable(row, false);
        lv_obj_set_clickable(row, true);
        lv_obj_add_event_cb(row, row_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *title = make_label(row, font_text, lv_color_white(), items[i].title);
        lv_obj_set_width(title, LV_PCT(100));
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(title, TEXT_PX + 6);

        char age[24], sub[520];
        format_age(items[i].updated_ms, age, sizeof age);
        snprintf(sub, sizeof sub, "%s   %s", age, items[i].cwd);
        lv_obj_t *detail = make_label(row, font_small, COLOR_DIM, sub);
        lv_obj_set_width(detail, LV_PCT(100));
        lv_label_set_long_mode(detail, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(detail, SMALL_PX + 4);
        session_rows[i] = row;
    }
    if (count == 0) {
        list_status("No sessions yet. Press N to start one.", false);
        update_new_hint();
    } else {
        list_status("", false);
        select_row(0);
    }
}

/* ---- 会話 ---- */

static void chat_status(void)
{
    const char *text = "Ready";
    lv_color_t color = COLOR_OK;
    if (approval_count > 0) {
        text = "Waiting for your approval";
        color = COLOR_ACCENT;
    } else if (in_turn) {
        text = "Working...";
        color = COLOR_ACCENT;
    }
    lv_label_set_text(lbl_chat_status, text);
    lv_obj_set_style_text_color(lbl_chat_status, color, 0);
    if (in_turn)
        lv_obj_set_hidden(btn_stop, false);
    else
        lv_obj_set_hidden(btn_stop, true);
}

static void scroll_to_end(void)
{
    lv_obj_update_layout(transcript);
    lv_obj_scroll_to_y(transcript, lv_obj_get_scroll_y(transcript) + lv_obj_get_scroll_bottom(transcript),
                       LV_ANIM_OFF);
}

/* 会話に 1 つ足す。古いものは消す */
static lv_obj_t *add_item(const lv_font_t *font, lv_color_t color, const char *text)
{
    while (item_count >= ITEMS_MAX) {
        lv_obj_t *oldest = lv_obj_get_child(transcript, 0);
        if (!oldest)
            break;
        for (int i = 0; i < TOOLS_MAX; i++)
            if (tools[i].label == oldest)
                tools[i].label = NULL;
        if (oldest == stream_label)
            stream_label = NULL;
        lv_obj_delete(oldest);
        item_count--;
    }
    lv_obj_t *label = make_label(transcript, font, color, text);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    item_count++;
    if (follow)
        scroll_to_end();
    return label;
}

static void add_user(const char *text)
{
    static char line[40 * 1024];
    snprintf(line, sizeof line, "> %s", text);
    add_item(font_text, COLOR_ACCENT, line);
}

static void add_note(const char *text, bool error)
{
    add_item(font_small, error ? COLOR_ERROR : COLOR_DIM, text);
}

static void stream_flush(void)
{
    if (stream_label && stream_dirty) {
        lv_label_set_text(stream_label, stream_buf ? stream_buf : "");
        if (follow)
            scroll_to_end();
    }
    stream_dirty = false;
    stream_flush_ms = lv_tick_get();
}

static void stream_close(void)
{
    stream_flush();
    stream_label = NULL;
    stream_id[0] = '\0';
    stream_len = 0;
}

static void clear_chat(void)
{
    agent_ime_cancel();
    stream_close();
    lv_obj_clean(transcript);
    item_count = 0;
    memset(tools, 0, sizeof tools);
    follow = true;
    in_turn = false;
    lv_textarea_set_text(input, "");
}

static void approvals_show(void);

static void approvals_clear(void)
{
    for (int i = 0; i < approval_count; i++) {
        free(approvals[i].title);
        free(approvals[i].detail);
    }
    approval_count = 0;
    approvals_show();
}

static void leave_chat(void)
{
    agent_link_close();
    approvals_clear();
    show_page(PAGE_LIST);
    request_list();     /* 今のセッションがいちばん上に来る */
}

static void send_input(void)
{
    if (approval_count)
        return;
    if (agent_ime_composing()) {
        agent_ime_key(KEYS_ENTER);
        return;
    }
    static char text[36 * 1024];
    if (strlen(lv_textarea_get_text(input)) >= sizeof text) {
        add_note("Prompt too long. Shorten it before sending.", true);
        return;
    }
    snprintf(text, sizeof text, "%s", lv_textarea_get_text(input));
    /* 前後の空白を落とす */
    char *start = text;
    while (*start == ' ' || *start == '\n')
        start++;
    size_t len = strlen(start);
    while (len > 0 && (start[len - 1] == ' ' || start[len - 1] == '\n'))
        start[--len] = '\0';
    if (len == 0)
        return;
    if (in_turn) {
        add_note("Still working. Wait for the answer, or press Esc to stop it.", false);
        return;
    }
    follow = true;
    add_user(start);
    agent_link_send(start);
    lv_textarea_set_text(input, "");
}

static void stop_turn(void)
{
    if (in_turn)
        agent_link_interrupt();
}

static void back_clicked(lv_event_t *e) { (void)e; leave_chat(); }
static void stop_clicked(lv_event_t *e) { (void)e; stop_turn(); }
static void send_clicked(lv_event_t *e) { (void)e; send_input(); }

static void transcript_scrolled(lv_event_t *e)
{
    (void)e;
    /* 指で上へ送ったら、新しい行を追いかけるのをやめる。いちばん下に戻したら、また追いかける */
    follow = lv_obj_get_scroll_bottom(transcript) <= 4;
}

static void answer_approval(const char *decision)
{
    if (approval_count == 0)
        return;
    if (strcmp(decision, "allow_session") == 0 && !approvals[0].can_session)
        return;
    agent_link_approve(approvals[0].id, decision);
    /* 枠は approval_done が届いたら片づける */
}

static void allow_clicked(lv_event_t *e) { (void)e; answer_approval("allow"); }
static void session_clicked(lv_event_t *e) { (void)e; answer_approval("allow_session"); }
static void deny_clicked(lv_event_t *e) { (void)e; answer_approval("deny"); }

static void approvals_show(void)
{
    agent_ime_pause(approval_count > 0);
    if (approval_count == 0) {
        lv_obj_set_hidden(approval_box, true);
    } else {
        bool typing = agent_ime_composing();
        lv_label_set_text(lv_obj_get_child(btn_allow, 0), typing ? "Allow" : "Allow (Y)");
        lv_label_set_text(lv_obj_get_child(btn_approval_session, 0), typing ? "Allow for session" : "Allow for session (S)");
        lv_label_set_text(lv_obj_get_child(btn_deny, 0), typing ? "Deny" : "Deny (N)");
        lv_label_set_text(lbl_approval_title, approvals[0].title);
        lv_label_set_text(lbl_approval_detail, approvals[0].detail);
        if (approvals[0].can_session)
            lv_obj_set_hidden(btn_approval_session, false);
        else
            lv_obj_set_hidden(btn_approval_session, true);
        lv_obj_set_hidden(approval_box, false);
    }
    chat_status();
}

static void build_chat_page(lv_obj_t *screen, bool learn)
{
    page_chat = make_box(screen);
    lv_obj_set_size(page_chat, SCREEN_W, SCREEN_H);

    lv_obj_t *side = make_box(page_chat);
    lv_obj_set_size(side, SIDE_W, SCREEN_H);
    lv_obj_set_style_pad_all(side, PAD, 0);
    lv_obj_set_style_pad_row(side, 10, 0);
    lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);

    lv_obj_set_width(make_button(side, LV_SYMBOL_LEFT "  Sessions", back_clicked), LV_PCT(100));
    lbl_chat_agent = make_label(side, &lv_font_montserrat_20, lv_color_white(), "");
    lv_obj_set_width(lbl_chat_agent, LV_PCT(100));
    lv_label_set_long_mode(lbl_chat_agent, LV_LABEL_LONG_MODE_WRAP);
    lbl_chat_cwd = make_label(side, font_small, COLOR_DIM, "");
    lv_obj_set_width(lbl_chat_cwd, LV_PCT(100));
    lv_label_set_long_mode(lbl_chat_cwd, LV_LABEL_LONG_MODE_WRAP);
    lbl_chat_status = make_label(side, &lv_font_montserrat_20, COLOR_OK, "Ready");
    lv_obj_set_width(lbl_chat_status, LV_PCT(100));
    lv_obj_set_flex_grow(lbl_chat_status, 1);
    btn_stop = make_button(side, LV_SYMBOL_STOP "  Stop", stop_clicked);
    lv_obj_set_width(btn_stop, LV_PCT(100));
    lv_obj_t *hint = make_label(side, &lv_font_montserrat_14, COLOR_DIM,
                                "Ctrl+Space   ABC / JP\nEsc stop / back to sessions");
    lv_obj_set_width(hint, LV_PCT(100));

    const int main_w = SCREEN_W - SIDE_W;
    const int input_h = 64;

    transcript = lv_obj_create(page_chat);
    lv_obj_remove_style_all(transcript);
    lv_obj_set_pos(transcript, SIDE_W, 0);
    lv_obj_set_size(transcript, main_w, SCREEN_H - input_h);
    lv_obj_set_style_pad_all(transcript, PAD, 0);
    lv_obj_set_style_pad_row(transcript, 10, 0);
    lv_obj_set_flex_flow(transcript, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(transcript, LV_DIR_VER);
    lv_obj_add_event_cb(transcript, transcript_scrolled, LV_EVENT_SCROLL_END, NULL);

    lv_obj_t *bar = make_box(page_chat);
    lv_obj_set_pos(bar, SIDE_W, SCREEN_H - input_h);
    lv_obj_set_size(bar, main_w, input_h);
    lv_obj_set_style_pad_all(bar, 8, 0);
    lv_obj_set_style_pad_column(bar, 8, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);

    input = lv_textarea_create(bar);
    lv_obj_set_flex_grow(input, 1);
    lv_obj_set_height(input, 48);
    lv_textarea_set_one_line(input, true);
    lv_obj_set_style_text_font(input, font_text, 0);
    lv_obj_set_style_bg_color(input, COLOR_PANEL, 0);
    lv_obj_set_style_border_color(input, COLOR_BUTTON, 0);
    lv_textarea_set_placeholder_text(input, "Type a prompt and press Enter");
    lv_obj_add_state(input, LV_STATE_FOCUSED);      /* カーソルを出す */
    lv_obj_t *send = make_button(bar, "Send", send_clicked);
    lv_obj_set_width(send, 138);
    agent_ime_create(page_chat, bar, input, send, font_text, SIDE_W, main_w, SCREEN_H - input_h, learn);

    /* 承認の枠：会話の右半分に重ねる */
    approval_box = lv_obj_create(page_chat);
    lv_obj_remove_style_all(approval_box);
    lv_obj_set_size(approval_box, 820, SCREEN_H - 2 * PAD);
    lv_obj_set_pos(approval_box, SCREEN_W - 820 - PAD, PAD);
    lv_obj_set_style_bg_opa(approval_box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(approval_box, COLOR_PANEL, 0);
    lv_obj_set_style_border_width(approval_box, 2, 0);
    lv_obj_set_style_border_color(approval_box, COLOR_ACCENT, 0);
    lv_obj_set_style_radius(approval_box, 10, 0);
    lv_obj_set_style_pad_all(approval_box, 14, 0);
    lv_obj_set_style_pad_row(approval_box, 10, 0);
    lv_obj_set_flex_flow(approval_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(approval_box, false);

    lbl_approval_title = make_label(approval_box, font_text, COLOR_ACCENT, "");
    lv_obj_set_width(lbl_approval_title, LV_PCT(100));
    lv_label_set_long_mode(lbl_approval_title, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t *detail_box = lv_obj_create(approval_box);
    lv_obj_remove_style_all(detail_box);
    lv_obj_set_width(detail_box, LV_PCT(100));
    lv_obj_set_flex_grow(detail_box, 1);
    lv_obj_set_scroll_dir(detail_box, LV_DIR_VER);
    lbl_approval_detail = make_label(detail_box, font_small, lv_color_white(), "");
    lv_obj_set_width(lbl_approval_detail, LV_PCT(100));
    lv_label_set_long_mode(lbl_approval_detail, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t *buttons = make_box(approval_box);
    lv_obj_set_size(buttons, LV_PCT(100), 52);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(buttons, 10, 0);
    btn_allow = make_button(buttons, "Allow (Y)", allow_clicked);
    lv_obj_set_style_bg_color(btn_allow, lv_palette_darken(LV_PALETTE_GREEN, 2), 0);
    lv_obj_set_flex_grow(btn_allow, 1);
    btn_approval_session = make_button(buttons, "Allow for session (S)", session_clicked);
    lv_obj_set_flex_grow(btn_approval_session, 1);
    btn_deny = make_button(buttons, "Deny (N)", deny_clicked);
    lv_obj_set_style_bg_color(btn_deny, lv_palette_darken(LV_PALETTE_RED, 2), 0);
    lv_obj_set_flex_grow(btn_deny, 1);
    lv_obj_set_hidden(approval_box, true);
}

static void chat_header(const char *cwd)
{
    if (chat_model[0])
        lv_label_set_text_fmt(lbl_chat_agent, "%s\n%s", agent_names[agent], chat_model);
    else
        lv_label_set_text(lbl_chat_agent, agent_names[agent]);
    if (cwd)
        lv_label_set_text(lbl_chat_cwd, cwd);
}

/* ---- ブリッジからの出来事 ---- */

static void on_ready(void)
{
    link_ready = true;
    request_list();
}

static void on_opened(const char *agent_id, const char *session, const char *cwd, const char *model)
{
    (void)agent_id;
    (void)session;
    opening = false;
    clear_chat();
    snprintf(chat_model, sizeof chat_model, "%s", model);
    chat_header(cwd);
    list_status("", false);
    show_page(PAGE_CHAT);
    chat_status();
}

static void on_history(bool from_user, const char *text)
{
    if (from_user)
        add_user(text);
    else
        add_item(font_text, lv_color_white(), text);
}

static void on_history_end(void)
{
    follow = true;
    scroll_to_end();
}

static void on_session(const char *session, const char *model)
{
    (void)session;
    snprintf(chat_model, sizeof chat_model, "%s", model);
    chat_header(NULL);
}

static void on_turn_start(void)
{
    in_turn = true;
    chat_status();
}

static void on_turn_end(const char *status, const char *error)
{
    stream_close();
    in_turn = false;
    if (strcmp(status, "interrupted") == 0) {
        add_note("Stopped.", false);
    } else if (strcmp(status, "ok") != 0) {
        static char line[NOTE_MAX];
        snprintf(line, sizeof line, "Error: %s", error && *error ? error : status);
        add_note(line, true);
    }
    chat_status();
}

static void on_text(const char *id, const char *delta)
{
    if (!stream_label || strcmp(id, stream_id) != 0) {
        stream_close();
        snprintf(stream_id, sizeof stream_id, "%s", id);
        stream_label = add_item(font_text, lv_color_white(), "");
    }
    size_t add = strlen(delta);
    if (stream_len + add + 1 > stream_cap) {
        size_t cap = stream_cap ? stream_cap : 4096;
        while (cap < stream_len + add + 1)
            cap *= 2;
        char *grown = realloc(stream_buf, cap);
        if (!grown)
            return;
        stream_buf = grown;
        stream_cap = cap;
    }
    memcpy(stream_buf + stream_len, delta, add + 1);
    stream_len += add;
    stream_dirty = true;
}

static void on_text_end(const char *id)
{
    if (stream_label && strcmp(id, stream_id) == 0)
        stream_close();
}

/* 先頭の 1 行だけ（長ければ切る） */
static void first_line(const char *text, char *out, size_t size)
{
    size_t n = 0;
    while (text[n] && text[n] != '\n' && n + 1 < size)
        n++;
    /* UTF-8 の途中で切らない */
    while (n > 0 && text[n] && ((unsigned char)text[n] & 0xC0) == 0x80)
        n--;
    memcpy(out, text, n);
    out[n] = '\0';
}

static void on_tool_start(const char *id, const char *name, const char *summary)
{
    stream_close();
    char head[600], line[800];
    first_line(summary, head, sizeof head);
    snprintf(line, sizeof line, LV_SYMBOL_PLAY " %s  %s", name, head);
    lv_obj_t *label = add_item(font_small, COLOR_DIM, line);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(label, SMALL_PX + 6);
    /* 終わりが届いたら印を付けるので、覚えておく（空きがなければ、いちばん古いところを使う） */
    static int next;
    int slot = -1;
    for (int i = 0; i < TOOLS_MAX; i++)
        if (!tools[i].label)
            slot = i;
    if (slot < 0)
        slot = next++ % TOOLS_MAX;
    snprintf(tools[slot].id, sizeof tools[slot].id, "%s", id);
    tools[slot].label = label;
}

static void on_tool_end(const char *id, const char *name, bool ok, const char *output)
{
    (void)name;
    (void)output;
    for (int i = 0; i < TOOLS_MAX; i++) {
        if (!tools[i].label || strcmp(tools[i].id, id) != 0)
            continue;
        /* 先頭の印（実行中）を、結果の印に替える */
        const char *old = lv_label_get_text(tools[i].label);
        const char *rest = strchr(old, ' ');
        char line[820];
        snprintf(line, sizeof line, "%s%s", ok ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE, rest ? rest : "");
        lv_label_set_text(tools[i].label, line);
        lv_obj_set_style_text_color(tools[i].label, ok ? COLOR_DIM : COLOR_ERROR, 0);
        tools[i].label = NULL;
        return;
    }
}

static char *copy_text(const char *text)
{
    size_t len = strlen(text);
    char *copy = malloc(len + 1);
    if (copy)
        memcpy(copy, text, len + 1);
    return copy;
}

static void on_approval(const char *id, const char *title, const char *detail, bool can_session)
{
    if (approval_count >= APPROVALS_MAX) {
        agent_link_approve(id, "deny");     /* 覚えきれない分は断る */
        return;
    }
    approval_t *a = &approvals[approval_count];
    snprintf(a->id, sizeof a->id, "%s", id);
    a->title = copy_text(title);
    a->detail = copy_text(detail);
    a->can_session = can_session;
    if (!a->title || !a->detail) {
        free(a->title);
        free(a->detail);
        agent_link_approve(id, "deny");
        return;
    }
    approval_count++;
    approvals_show();
}

static void on_approval_done(const char *id)
{
    for (int i = 0; i < approval_count; i++) {
        if (strcmp(approvals[i].id, id) != 0)
            continue;
        free(approvals[i].title);
        free(approvals[i].detail);
        memmove(&approvals[i], &approvals[i + 1], (size_t)(approval_count - i - 1) * sizeof approvals[0]);
        approval_count--;
        break;
    }
    approvals_show();
}

static void on_error(const char *message)
{
    opening = false;
    if (page == PAGE_CHAT) {
        static char line[NOTE_MAX];
        snprintf(line, sizeof line, "Error: %s", message);
        add_note(line, true);
    } else {
        list_status(message, true);
    }
}

static void on_lost(void)
{
    link_ready = false;
    opening = false;
    in_turn = false;
    approvals_clear();
    if (page == PAGE_CHAT) {
        stream_close();
        show_page(PAGE_LIST);
    }
    list_status("The bridge is not connected.\nCheck the network and SSH, then press R to try again.", true);
}

static const agent_events_t view_events = {
    .ready = on_ready,
    .sessions = on_sessions,
    .opened = on_opened,
    .history = on_history,
    .history_end = on_history_end,
    .session = on_session,
    .turn_start = on_turn_start,
    .turn_end = on_turn_end,
    .text = on_text,
    .text_end = on_text_end,
    .tool_start = on_tool_start,
    .tool_end = on_tool_end,
    .approval = on_approval,
    .approval_done = on_approval_done,
    .error = on_error,
    .lost = on_lost,
};

static void connect_bridge(void)
{
    link_ready = false;
    if (!bridge_command[0])
        return;
    list_status("Connecting...", false);
    if (!agent_link_start(bridge_command, &view_events))
        on_lost();
}

/* ---- キー ---- */

static void list_key(uint32_t key)
{
    if (key == KEYS_ESC) {
        if (quit_cb)
            quit_cb();
    } else if (key == KEYS_UP) {
        select_row(selected - 1);
    } else if (key == KEYS_DOWN) {
        select_row(selected + 1);
    } else if (key == KEYS_ENTER) {
        open_selected();
    } else if (key == KEYS_TAB) {
        agent = 1 - agent;
        request_list();
    } else if (key == 'n' || key == 'N') {
        open_new();
    } else if (key == 'r' || key == 'R') {
        if (agent_link_running())
            request_list();
        else
            connect_bridge();
    }
}

static void chat_key(uint32_t key)
{
    if (approval_count > 0) {
        /* ローマ字入力中に承認が割り込んだら、続きの y/s/n で回答しない。 */
        if (agent_ime_composing() && key != KEYS_ESC)
            return;
        /* 承認の枠が出ている間は、答えのキーだけを受ける（打ちかけの文に混ざらないように） */
        if (key == 'y' || key == 'Y')
            answer_approval("allow");
        else if (key == 's' || key == 'S')
            answer_approval("allow_session");
        else if (key == 'n' || key == 'N')
            answer_approval("deny");
        else if (key == KEYS_ESC)
            stop_turn();
        return;
    }
    if (agent_ime_key(key))
        return;
    if (key == KEYS_ESC) {
        if (in_turn)
            stop_turn();
        else
            leave_chat();
    } else if (key == KEYS_ENTER) {
        send_input();
    } else if (key == KEYS_BACKSPACE) {
        lv_textarea_delete_char(input);
    } else if (key == KEYS_LEFT) {
        lv_textarea_cursor_left(input);
    } else if (key == KEYS_RIGHT) {
        lv_textarea_cursor_right(input);
    } else if (key == KEYS_UP) {
        follow = false;
        int32_t up = lv_obj_get_scroll_top(transcript);
        lv_obj_scroll_by(transcript, 0, up < SCROLL_STEP ? up : SCROLL_STEP, LV_ANIM_OFF);
    } else if (key == KEYS_DOWN) {
        int32_t down = lv_obj_get_scroll_bottom(transcript);
        lv_obj_scroll_by(transcript, 0, -(down < SCROLL_STEP ? down : SCROLL_STEP), LV_ANIM_OFF);
        follow = lv_obj_get_scroll_bottom(transcript) <= 4;
    } else if (key >= 0x20 && key <= 0x7E) {
        lv_textarea_add_char(input, key);
    }
}

static void on_key(uint32_t key)
{
    if (page == PAGE_LIST)
        list_key(key);
    else
        chat_key(key);
}

/* ---- 外から ---- */

void agent_view_create(lv_obj_t *screen, const char *command, const char *font_path, void (*quit)(void))
{
    quit_cb = quit;
    snprintf(bridge_command, sizeof bridge_command, "%s", command ? command : "");
    load_fonts(font_path);

    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_scrollable(screen, false);
    build_list_page(screen);
    build_chat_page(screen, command != NULL);
    show_page(PAGE_LIST);
    request_list();
    update_new_hint();

    keys_source_open(lv_obj_get_display(screen), on_key);
    keys_source_set_editor(true);
    keys_source_suppress_repeat(true);
    keys_source_enable(true);

    if (bridge_command[0])
        connect_bridge();
    else
        list_status("No bridge command.\nSet it with --bridge.", true);
}

void agent_view_poll(void)
{
    keys_source_poll();
    agent_link_poll();
    if (stream_dirty && lv_tick_elaps(stream_flush_ms) >= STREAM_FLUSH_MS)
        stream_flush();
}

void agent_view_demo_line(const char *line)
{
    agent_link_handle_line(line, &view_events);
    stream_flush();
}

void agent_view_demo_key(uint32_t key)
{
    on_key(key);
}
