#include "muse_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "keys_source.h"
#include "muse_ime.h"
#include "stroke.h"

#define SCREEN_W        1920
#define SCREEN_H        480
#define HERE_X          800     /* 今見ている点の位置 */
#define STEP_X          380     /* 過去の点の間隔 */
#define LATER_X         44      /* 今見ている点より後ろの点の間隔（右の端に寄せる） */
#define MARGIN          40
#define TEXT_DX         (-12)   /* 点に付く字（依頼、答え、見出し）の左端。点の左端にそろえる */
#define REQUEST_Y       28      /* 依頼は点のすぐ上 */
#define PANEL_W         (SCREEN_W - HERE_X - MARGIN)
#define PANEL_Y         134
#define FOOT_Y          408
#define TEXT_PX         24
#define TITLE_PX        52
#define LINE_SPACE      6
#define LINE_PX         (TEXT_PX + LINE_SPACE)  /* 答えの欄の高さは、行の途中で切れないようにこの倍数にする */
#define PANEL_H         (9 * LINE_PX)
#define FULL_H          (12 * LINE_PX)
#define FULL_X          90      /* 広げた答えの左右の余白（左上の × をよける） */
#define FRAME_Y         156
#define FRAME_H         140
#define CORNER          20      /* 枠の四隅の点 */
#define PAST_MAX        3       /* 2 行の見出しを出す過去の点（左へ流れて消える 1 つを含む） */
#define DOTS_MAX        (ROAD_POINTS_MAX + PAST_MAX * ROAD_MARKS_MAX + ROAD_MARKS_MAX)
#define SCROLL_STEP     120
#define STREAM_FLUSH_MS 60
#define FRAME_MS        16
#define SWAY_FRAME_MS   33
#define FONT_MAX_BYTES  (40u * 1024u * 1024u)

#define COLOR_BACK      lv_color_hex(0x1C2B33)
#define COLOR_LINE      lv_color_hex(0x1877F2)
#define COLOR_ALLOW     lv_color_hex(0x0064E0)
#define COLOR_TEXT      lv_color_hex(0xF1F4F7)
#define COLOR_DIM       lv_color_hex(0xA7B4BD)
#define COLOR_RULE      lv_color_hex(0x3A4D58)
#define COLOR_BUTTON    lv_color_hex(0x2C3E48)
#define COLOR_FAILED    lv_color_hex(0xFF8A80)

static muse_actions_t act;
static const lv_font_t *font_text, *font_title;

static lv_obj_t *road_box;                      /* 線と見出し（答えを広げると隠す） */
static lv_obj_t *lbl_request;
static lv_obj_t *past_request[PAST_MAX], *past_heading[PAST_MAX];
static lv_obj_t *panel, *lbl_answer;
static lv_obj_t *lbl_start;
static lv_obj_t *input, *lbl_status, *btn_stop;
static lv_obj_t *approval_box, *connector, *frame, *lbl_title, *lbl_detail, *btn_session, *corners[4];

static float pos[ROAD_POINTS_MAX];              /* 点のいまの位置（目標へ滑っていく） */
static int selected;
static bool online = true;
static char offline_reason[200];
static bool working, asking, can_allow_session, full, follow = true;
static bool text_dirty;
static uint32_t text_ms, frame_ms, sway_ms;
static float sway;                              /* 揺れの強さ。0 と 1 の間をゆっくり動く */
static float sway_px = 16, sway_speed = 1.2f;
static char status[200];

/* ---- フォント（skjar-agent と同じ探し方） ---- */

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

/* 読んだ中身はフォントが使い続けるので解放しない */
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
            lv_font_t *title = lv_tiny_ttf_create_data(data, (size_t)size, TITLE_PX);
            if (text && title) {
                text->fallback = &lv_font_montserrat_20;
                title->fallback = &lv_font_montserrat_40;
                font_text = text;
                font_title = title;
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
    font_title = &lv_font_montserrat_40;
    if (path) {
        if (!fonts_from_file(path))
            fprintf(stderr, "muse: font %s could not be read\n", path);
        return;
    }
    for (int i = 0; font_candidates[i]; i++)
        if (fonts_from_file(font_candidates[i]))
            return;
    fprintf(stderr, "muse: no Japanese font found (Japanese text will not show). "
                    "Install fonts-ipafont-gothic or pass --font\n");
}

/* ---- 小物 ---- */

static lv_obj_t *make_box(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    return box;
}

static lv_obj_t *make_fill(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t color)
{
    lv_obj_t *box = make_box(parent, x, y, w, h);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, color, 0);
    return box;
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, "");
    return label;
}

/* 1 行だけの字。長ければ … で切る */
static lv_obj_t *make_line(lv_obj_t *parent, lv_color_t color, int x, int y, int w)
{
    lv_obj_t *label = make_label(parent, font_text, color);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, w, TEXT_PX + 6);
    return label;
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_color_t color, int x, int y, int w, int h,
                             lv_event_cb_t cb, const char *arg)
{
    lv_obj_t *btn = make_fill(parent, x, y, w, h, color);
    lv_obj_set_style_radius(btn, h / 2, 0);
    lv_obj_set_clickable(btn, true);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, (void *)(uintptr_t)arg);
    lv_obj_t *label = make_label(btn, font_text, COLOR_TEXT);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return btn;
}

/* 依頼に改行があっても 1 行で見せる */
static void set_line(lv_obj_t *label, const char *text)
{
    char line[600];
    size_t n = 0;
    while (text[n] && n + 1 < sizeof line) {
        line[n] = text[n] == '\n' || text[n] == '\r' ? ' ' : text[n];
        n++;
    }
    while (n > 0 && text[n] && ((unsigned char)text[n] & 0xC0) == 0x80)
        n--;
    line[n] = '\0';
    lv_label_set_text(label, line);
}

/* ---- 道 ---- */

static float target_x(int i)
{
    int last = road_count() - 1;
    if (i <= selected)
        return (float)(HERE_X - (selected - i) * STEP_X);
    return LV_MAX((float)(HERE_X + 60), (float)(SCREEN_W - MARGIN - (last - i) * LATER_X));
}

static void draw_road(bool sway_only)
{
    static stroke_dot_t dots[DOTS_MAX];
    int n = 0, count = road_count(), last = count - 1;
    stroke_scene_t s = { .end = HERE_X, .dots = dots };
    if (count == 0) {
        dots[n++] = (stroke_dot_t){ HERE_X, 14, COLOR_TEXT };
    } else {
        s.end = pos[last];
        s.sway_from = last > 0 ? pos[last - 1] : 0;
        s.sway_to = pos[last];
        s.sway = sway;
        for (int i = LV_MAX(0, selected - PAST_MAX); i < count; i++) {
            /* 印は、その点へ向かう線の上に並べる */
            const road_point_t *p = road_at(i);
            float from = i > 0 ? pos[i - 1] : 0, span = pos[i] - from;
            for (int m = 0; span > 200 && m < p->marks && n < DOTS_MAX; m++)
                dots[n++] = (stroke_dot_t){ from + span * (float)(m + 1) / (float)(p->marks + 1), 7,
                                            p->mark_ok[m] ? COLOR_DIM : COLOR_FAILED };
        }
        for (int i = 0; i < count && n < DOTS_MAX; i++)
            if (pos[i] > -20)
                dots[n++] = (stroke_dot_t){ pos[i], i == selected ? 14.0f : 11.0f,
                                            i == selected ? COLOR_TEXT : COLOR_LINE };
    }
    s.dot_count = n;
    stroke_draw(&s, sway_only);
    for (int k = 0; k < PAST_MAX; k++) {
        int i = selected - 1 - k;
        if (i >= 0 && !sway_only) {
            lv_obj_set_x(past_request[k], (int)pos[i] + TEXT_DX);
            lv_obj_set_x(past_heading[k], (int)pos[i] + TEXT_DX);
        }
    }
}

static bool move_points(void)
{
    bool moving = false;
    for (int i = 0; i < road_count(); i++) {
        float t = target_x(i), d = t - pos[i];
        if (fabsf(d) < 0.6f) {
            if (d != 0)
                moving = true;
            pos[i] = t;
        } else {
            pos[i] += d * 0.16f;
            moving = true;
        }
    }
    return moving;
}

/* ---- 表示をそろえる ---- */

static void show_status(void)
{
    char line[320];
    if (muse_ime_hint())
        snprintf(line, sizeof line, "%s", muse_ime_hint());
    else if (asking)
        snprintf(line, sizeof line, "答えを待っています");
    else if (working)
        snprintf(line, sizeof line, act.next ? "%s   ` 止める" : "%s   ` 待つのをやめる", status);
    else if (!online)
        snprintf(line, sizeof line, "%s", offline_reason);
    else if (full)
        snprintf(line, sizeof line, "Space 続き   ` 戻る");
    else if (road_count() == 0)
        snprintf(line, sizeof line, act.next ? "Ctrl+N でデモを始める   Esc 終わる" : "Enter 送る   Esc 終わる");
    else if (selected < road_count() - 1)
        snprintf(line, sizeof line, "Shift+Tab 前   Tab 次   Space 続き   Enter 広げる");
    else
        snprintf(line, sizeof line, "Shift+Tab 前   Space 続き   Enter 広げる%s", act.next ? "   Ctrl+N デモ" : "");
    lv_label_set_text(lbl_status, line);
    lv_obj_set_hidden(btn_stop, !working);
}

static void scroll_end(void)
{
    lv_obj_update_layout(panel);
    lv_obj_scroll_to_y(panel, lv_obj_get_scroll_y(panel) + lv_obj_get_scroll_bottom(panel), LV_ANIM_OFF);
}

static void show_answer(void)
{
    const road_point_t *p = road_at(selected);
    lv_label_set_text(lbl_answer, p && p->answer ? p->answer : "");
    text_dirty = false;
    text_ms = lv_tick_get();
}

static void show_all(void)
{
    const road_point_t *p = road_at(selected);
    bool approval_here = asking && selected == road_count() - 1;
    lv_obj_set_hidden(lbl_start, p != NULL);
    lv_obj_set_hidden(road_box, full);
    lv_obj_set_hidden(panel, !p || approval_here);
    lv_obj_set_hidden(approval_box, !approval_here);
    if (full) {
        lv_obj_set_pos(panel, FULL_X, 24);
        lv_obj_set_size(panel, SCREEN_W - 2 * FULL_X, FULL_H);
    } else {
        lv_obj_set_pos(panel, HERE_X + TEXT_DX, PANEL_Y);
        lv_obj_set_size(panel, PANEL_W - TEXT_DX, PANEL_H);
    }
    set_line(lbl_request, p ? p->request : "");
    for (int k = 0; k < PAST_MAX; k++) {
        const road_point_t *q = road_at(selected - 1 - k);
        char head[ROAD_NAME_MAX + 80] = "";
        if (q)
            road_heading(q, head, sizeof head);
        set_line(past_request[k], q ? q->request : "");
        set_line(past_heading[k], head);
        lv_obj_set_style_text_color(past_heading[k], q && q->state == ROAD_FAILED ? COLOR_FAILED : COLOR_TEXT, 0);
    }
    show_answer();
    show_status();
    draw_road(false);
}

static void select_point(int i)
{
    if (i < 0 || i >= road_count() || i == selected)
        return;
    selected = i;
    show_all();
    lv_obj_update_layout(panel);
    lv_obj_scroll_to_y(panel, 0, LV_ANIM_OFF);
    /* 作業中の点に戻ったら、また新しい行を追いかける */
    follow = working && i == road_count() - 1;
    if (follow)
        scroll_end();
}

static void set_full(bool on)
{
    if (on && road_count() == 0)
        return;
    full = on;
    show_all();
}

/* ---- 承認：線が枠になる ---- */

static void frame_grow(void *var, int32_t v)
{
    (void)var;
    int w = PANEL_W * v / 100;
    lv_obj_set_width(frame, w);
    for (int i = 0; i < 4; i++)
        lv_obj_set_pos(corners[i], HERE_X + (i % 2 ? w - 2 : 2) - CORNER / 2,
                       FRAME_Y + (i / 2 ? FRAME_H - 2 : 2) - CORNER / 2);
    lv_obj_set_style_opa(lbl_detail, (lv_opa_t)(v < 60 ? 0 : (v - 60) * 255 / 40), 0);
}

static void answer(const char *decision)
{
    if (!asking || (strcmp(decision, "allow_session") == 0 && !can_allow_session))
        return;
    if (act.approve)
        act.approve(decision);
}

static void approval_clicked(lv_event_t *e)
{
    answer((const char *)lv_event_get_user_data(e));
}

static void build_approval(lv_obj_t *screen)
{
    approval_box = make_box(screen, 0, 0, SCREEN_W, FOOT_Y);
    lv_obj_set_clickable(approval_box, false);
    lbl_title = make_line(approval_box, COLOR_TEXT, HERE_X + 30, 112, PANEL_W - 30);
    int y = STROKE_Y + 22;          /* 点のすぐ下から */
    connector = make_fill(approval_box, HERE_X - 4, y, 9, FRAME_Y - y, COLOR_LINE);
    frame = make_box(approval_box, HERE_X, FRAME_Y, PANEL_W, FRAME_H);
    lv_obj_set_style_border_width(frame, 5, 0);
    lv_obj_set_style_border_color(frame, COLOR_LINE, 0);
    lv_obj_t *scroll = make_box(frame, 24, 14, PANEL_W - 60, 106);
    lv_obj_set_scrollable(scroll, true);
    lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
    lbl_detail = make_label(scroll, font_text, COLOR_TEXT);
    lv_obj_set_width(lbl_detail, LV_PCT(100));
    lv_obj_set_style_text_line_space(lbl_detail, LINE_SPACE, 0);
    for (int i = 0; i < 4; i++)
        corners[i] = make_fill(approval_box, 0, 0, CORNER, CORNER, COLOR_LINE);
    make_button(approval_box, "Y  許可", COLOR_ALLOW, HERE_X, 322, 260, 70, approval_clicked, "allow");
    make_button(approval_box, "N  拒否", COLOR_BUTTON, HERE_X + 740, 322, 260, 70, approval_clicked, "deny");
    btn_session = make_button(approval_box, "S  このセッションは許可", COLOR_BUTTON, HERE_X + 280, 322, 440, 70,
                              approval_clicked, "allow_session");
}

/* ---- 画面を作る ---- */

static void stop_clicked(lv_event_t *e)
{
    (void)e;
    if (working && act.interrupt)
        act.interrupt();
}

/* ×：広げていれば戻り、そうでなければ終わる（作業中でも。Muse の作業は続く） */
static void close_clicked(lv_event_t *e)
{
    (void)e;
    if (full)
        set_full(false);
    else if (act.quit)
        act.quit();
}

static void panel_scrolled(lv_event_t *e)
{
    (void)e;
    /* 上へ送ったら追いかけるのをやめ、いちばん下に戻したらまた追いかける */
    follow = lv_obj_get_scroll_bottom(panel) <= 4;
}

/* 線の帯に触れたら、いちばん近い点へ移る */
static void road_clicked(lv_event_t *e)
{
    (void)e;
    lv_point_t p;
    lv_indev_t *indev = lv_indev_active();
    if (!indev)
        return;
    lv_indev_get_point(indev, &p);
    int best = -1;
    for (int i = 0; i < road_count(); i++)
        if (best < 0 || fabsf(pos[i] - (float)p.x) < fabsf(pos[best] - (float)p.x))
            best = i;
    select_point(best);
}

void muse_view_create(lv_obj_t *screen, const char *font_path, const muse_actions_t *actions,
                      float width, float speed)
{
    act = *actions;
    sway_px = width;
    sway_speed = speed;
    load_fonts(font_path);
    lv_obj_set_style_bg_color(screen, COLOR_BACK, 0);
    lv_obj_set_scrollable(screen, false);

    road_box = make_box(screen, 0, 0, SCREEN_W, FOOT_Y);
    lv_obj_t *line = stroke_create(road_box, SCREEN_W, COLOR_LINE, COLOR_BACK);
    lv_obj_set_pos(line, 0, 0);
    lv_obj_set_clickable(line, true);
    lv_obj_add_event_cb(line, road_clicked, LV_EVENT_CLICKED, NULL);
    stroke_set_sway(sway_px, sway_speed);
    lbl_request = make_line(road_box, COLOR_DIM, HERE_X + TEXT_DX, REQUEST_Y, PANEL_W - TEXT_DX);
    for (int k = 0; k < PAST_MAX; k++) {
        past_request[k] = make_line(road_box, COLOR_DIM, -STEP_X, PANEL_Y + 2, STEP_X - 30);
        past_heading[k] = make_line(road_box, COLOR_TEXT, -STEP_X, PANEL_Y + 36, STEP_X - 30);
    }

    lbl_start = make_label(screen, font_title, COLOR_TEXT);
    lv_label_set_text(lbl_start, "何をする？");
    lv_obj_set_pos(lbl_start, HERE_X + TEXT_DX, 150);

    panel = make_box(screen, HERE_X + TEXT_DX, PANEL_Y, PANEL_W - TEXT_DX, PANEL_H);
    lv_obj_set_scrollable(panel, true);
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);        /* 左へ流れる見出しと重ならないように */
    lv_obj_set_style_bg_color(panel, COLOR_BACK, 0);
    lv_obj_set_style_pad_right(panel, 24, 0);
    lv_obj_set_style_width(panel, 6, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(panel, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x5F7480), LV_PART_SCROLLBAR);
    lv_obj_add_event_cb(panel, panel_scrolled, LV_EVENT_SCROLL_END, NULL);
    lbl_answer = make_label(panel, font_text, COLOR_TEXT);
    lv_obj_set_width(lbl_answer, LV_PCT(100));
    lv_obj_set_style_text_line_space(lbl_answer, LINE_SPACE, 0);

    build_approval(screen);

    make_fill(screen, MARGIN, FOOT_Y, SCREEN_W - 2 * MARGIN, 2, COLOR_RULE);
    input = lv_textarea_create(screen);
    lv_obj_set_pos(input, MARGIN + 66, FOOT_Y + 8);
    lv_obj_set_size(input, 1006, 56);
    lv_textarea_set_one_line(input, true);
    lv_obj_set_style_text_font(input, font_text, 0);
    lv_obj_set_style_text_color(input, COLOR_TEXT, 0);
    lv_obj_set_style_bg_opa(input, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(input, 0, 0);
    lv_obj_set_style_outline_width(input, 0, 0);
    lv_obj_set_style_pad_hor(input, 8, 0);
    lv_obj_set_style_border_color(input, COLOR_LINE, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_text_color(input, COLOR_DIM, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_textarea_set_placeholder_text(input, "次の依頼を打つ");
    lv_obj_add_state(input, LV_STATE_FOCUSED);
    lbl_status = make_line(screen, COLOR_DIM, 1130, FOOT_Y + 19, SCREEN_W - 1130 - MARGIN);
    lv_obj_set_style_text_align(lbl_status, LV_TEXT_ALIGN_RIGHT, 0);
    btn_stop = make_button(screen, "", COLOR_BACK, 1130, FOOT_Y + 4, SCREEN_W - 1130, 66, stop_clicked, NULL);
    lv_obj_set_style_bg_opa(btn_stop, LV_OPA_TRANSP, 0);    /* 状態の字そのものを押せるようにする */

    muse_ime_create(screen, input, font_text, MARGIN, FOOT_Y, SCREEN_W - 2 * MARGIN, show_status);

    /* 終わるボタン（左上。ほかのアプリと同じ場所）。答えや承認の上に出すので、最後に作る */
    lv_obj_t *btn_close = make_button(screen, LV_SYMBOL_CLOSE, COLOR_BUTTON, 10, 10, 60, 60, close_clicked, NULL);
    lv_obj_set_style_text_font(lv_obj_get_child(btn_close, 0), &lv_font_montserrat_20, 0);
    lv_obj_set_ext_click_area(btn_close, 10);

    show_all();
}

/* ---- 動き ---- */

void muse_view_poll(void)
{
    uint32_t now = lv_tick_get();
    if (text_dirty && now - text_ms >= STREAM_FLUSH_MS) {
        show_answer();
        if (follow)
            scroll_end();
    }
    uint32_t dt = now - frame_ms;
    if (dt < FRAME_MS)
        return;
    frame_ms = now;
    float goal = working && !asking ? 1.0f : 0.0f;
    if (sway != goal) {
        sway += (goal - sway) * LV_MIN(1.0f, (float)dt * 0.003f);
        if (fabsf(goal - sway) < 0.01f)
            sway = goal;
    }
    bool settling = sway != goal || sway > 0;
    if (move_points()) {
        stroke_advance((float)LV_MIN(dt, 50) / 1000.0f);
        sway_ms = now;
        if (!full)
            draw_road(false);
    } else if (settling && now - sway_ms >= SWAY_FRAME_MS) {
        stroke_advance((float)LV_MIN(now - sway_ms, 100) / 1000.0f);
        sway_ms = now;
        if (!full)
            draw_road(sway > 0);
    }
}

/* ---- 出来事 ---- */

static void turn_start(const char *request, bool stay)
{
    int before = selected;
    bool forget = road_count() == ROAD_POINTS_MAX;
    if (!road_begin(request))
        return;
    int last = road_count() - 1;
    if (forget)
        memmove(&pos[0], &pos[1], (ROAD_POINTS_MAX - 1) * sizeof pos[0]);
    /* 新しい点は、いまの先端の少し先から出てくる */
    pos[last] = last > 0 ? LV_MAX(pos[last - 1] + 60, (float)HERE_X + 60) : HERE_X;
    selected = stay ? LV_MAX(0, before - (forget ? 1 : 0)) : last;
    working = true;
    if (!stay) {
        full = false;
        follow = true;
    }
    snprintf(status, sizeof status, "考えています");
    show_all();
}

void muse_view_turn_start(const char *request)
{
    turn_start(request, false);
}

/* 前の答えを読んでいる途中なら、見ている所は動かさない（線の先だけが動く） */
void muse_view_incoming(const char *request)
{
    turn_start(request, road_count() > 0 && (full || selected < road_count() - 1));
}

void muse_view_online(bool on, const char *reason)
{
    online = on;
    snprintf(offline_reason, sizeof offline_reason, "%s", reason);
    show_status();
}

void muse_view_status(const char *text)
{
    snprintf(status, sizeof status, "%s", text);
    show_status();
}

void muse_view_text(const char *delta)
{
    road_text(delta);
    if (selected == road_count() - 1)
        text_dirty = true;
}

void muse_view_text_end(void)
{
    road_text_end();
}

void muse_view_text_clear(void)
{
    road_text_clear();
    if (selected == road_count() - 1)
        text_dirty = true;
}

void muse_view_edit(const char *path, int added, int removed, bool ok)
{
    road_edit(path, added, removed, ok);
    if (!full)
        draw_road(false);
}

void muse_view_command(const char *command, bool ok)
{
    road_command(command, ok);
    if (!full)
        draw_road(false);
}

void muse_view_approval(const char *title, const char *detail, bool can_session)
{
    asking = true;
    can_allow_session = can_session;
    full = false;
    selected = road_count() - 1;        /* 前の点を見ていても、聞かれている点へ戻る */
    lv_label_set_text(lbl_title, title);
    lv_label_set_text(lbl_detail, detail);
    lv_obj_set_hidden(btn_session, !can_session);
    show_all();
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, frame);
    lv_anim_set_exec_cb(&a, frame_grow);
    lv_anim_set_values(&a, 0, 100);
    lv_anim_set_duration(&a, 320);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void muse_view_approval_done(void)
{
    asking = false;
    show_all();
}

void muse_view_turn_end(road_state_t state, const char *error)
{
    if (state == ROAD_FAILED && error && *error) {
        road_text_end();
        road_text(error);
    }
    road_end(state);
    working = false;
    asking = false;
    bool here = selected == road_count() - 1, back = follow;
    if (here) {
        show_all();
        /* 結論は先頭にあることが多いので、先頭に戻す。自分で送っていたら動かさない */
        if (back) {
            lv_obj_update_layout(panel);
            lv_obj_scroll_to_y(panel, 0, LV_ANIM_OFF);
        }
    } else {
        show_status();
        draw_road(false);
    }
}

/* ---- キー ---- */

static void change_sway(uint32_t key)
{
    if (key == KEYS_UP || key == KEYS_DOWN)
        sway_px = LV_CLAMP(0.0f, sway_px + (key == KEYS_UP ? 2.0f : -2.0f), 32.0f);
    else
        sway_speed = LV_CLAMP(0.0f, sway_speed + (key == KEYS_RIGHT ? 0.2f : -0.2f), 6.0f);
    stroke_set_sway(sway_px, sway_speed);
    char line[80];
    snprintf(line, sizeof line, "揺れ幅 %.0f   速さ %.1f", (double)sway_px, (double)sway_speed);
    lv_label_set_text(lbl_status, line);
}

static void send_input(void)
{
    const char *text = lv_textarea_get_text(input);
    while (*text == ' ')
        text++;
    if (!*text) {
        set_full(!full);
        return;
    }
    if (working) {
        lv_label_set_text(lbl_status, "まだ作業中です。終わってから送れます");
        return;
    }
    size_t len = strlen(text) + 1;
    char *copy = malloc(len);
    if (!copy)
        return;
    memcpy(copy, text, len);
    if (act.send && act.send(copy))
        lv_textarea_set_text(input, "");
    else
        lv_label_set_text(lbl_status, "まだつながっていないので、送れません");
    free(copy);
}

/* Space：答えの続きへ。1 行重ねて送り、最後まで読んだら先頭に戻る */
static void read_on(void)
{
    if (road_count() == 0)
        return;
    lv_obj_update_layout(panel);
    int32_t down = lv_obj_get_scroll_bottom(panel), page = lv_obj_get_height(panel) - LINE_PX;
    if (down > 0)
        lv_obj_scroll_by(panel, 0, -LV_MIN(down, page), LV_ANIM_OFF);
    else if (!(working && selected == road_count() - 1))    /* 届いている途中なら、下端で続きを待つ */
        lv_obj_scroll_to_y(panel, 0, LV_ANIM_OFF);
    follow = lv_obj_get_scroll_bottom(panel) <= 4;
}

/* `：広げていれば戻り、作業中なら止める。どちらかをしたら true */
static bool go_back(void)
{
    if (full)
        set_full(false);
    else if (working && act.interrupt)
        act.interrupt();
    else
        return false;
    return true;
}

void muse_view_key(uint32_t key)
{
    bool ctrl = (key & KEYS_CTRL) != 0;
    uint32_t k = KEYS_KEY(key);
    bool arrow = k == KEYS_UP || k == KEYS_DOWN || k == KEYS_LEFT || k == KEYS_RIGHT;
    bool empty = lv_textarea_get_text(input)[0] == '\0';
    /* 確定していない字があるうちは、承認を聞かれていても日本語入力が先（ローマ字の y、s、n を答えにしない） */
    if (muse_ime_composing() || (!asking && !(empty && k == '`'))) {
        if (muse_ime_key(key))
            return;
    }
    if (ctrl) {
        if (arrow)
            change_sway(k);
        else if (k == 'n' && !working && act.next)
            act.next();
        return;
    }
    if (asking) {
        /* 打ちかけの文に混ざらないように、答えのキーだけを受ける */
        if (k == 'y' || k == 'Y')
            answer("allow");
        else if (k == 's' || k == 'S')
            answer("allow_session");
        else if (k == 'n' || k == 'N')
            answer("deny");
        else if ((k == KEYS_ESC || k == '`') && act.interrupt)
            act.interrupt();
        return;
    }
    if (k == KEYS_ESC) {
        if (go_back())
            return;
        if (!empty)
            lv_textarea_set_text(input, "");
        else if (act.quit)
            act.quit();
    } else if (empty && k == '`') {
        go_back();          /* Esc は別のレイヤーにあるので、その代わり。アプリは終わらせない */
    } else if (empty && k == ' ') {
        read_on();
    } else if (k == KEYS_ENTER) {
        send_input();
    } else if (k == KEYS_TAB) {
        select_point(selected + ((key & KEYS_SHIFT) ? -1 : 1));
    } else if (k == KEYS_BACKSPACE) {
        lv_textarea_delete_char(input);
    } else if (k == KEYS_UP) {
        int32_t up = lv_obj_get_scroll_top(panel);
        lv_obj_scroll_by(panel, 0, LV_MIN(LV_MAX(up, 0), SCROLL_STEP), LV_ANIM_OFF);
        follow = false;
    } else if (k == KEYS_DOWN) {
        int32_t down = lv_obj_get_scroll_bottom(panel);
        lv_obj_scroll_by(panel, 0, -LV_MIN(LV_MAX(down, 0), SCROLL_STEP), LV_ANIM_OFF);
        follow = lv_obj_get_scroll_bottom(panel) <= 4;
    } else if (k == KEYS_LEFT) {
        if (empty)
            select_point(selected - 1);
        else
            lv_textarea_cursor_left(input);
    } else if (k == KEYS_RIGHT) {
        if (empty)
            select_point(selected + 1);
        else
            lv_textarea_cursor_right(input);
    } else if (k >= 0x20 && k <= 0x7E) {
        lv_textarea_add_char(input, k);
    }
}
