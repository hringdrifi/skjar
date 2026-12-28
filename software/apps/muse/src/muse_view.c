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
#define TALK_X          (MARGIN + 60 + 10)  /* 「話す」ボタン。A / あ のすぐ右 */
#define TALK_W          110
#define INPUT_END       1112
#define DRAG_START      14      /* これだけ横に動いたら、ドラッグ */
#define FLICK_SPEED     0.35f   /* px/ms。これより速く離したら、はじいた向きの次の点へ */
#define OLDER_NEAR      3       /* 残りの古い点がこれより少なくなったら、続きを読む */
#define TALK_AWAY       40      /* 指がこれより外へ出たら、離しても送らない */
#define TEXT_PX         24
#define SIDES_MAX       4       /* 並べるサイドの数。muse_bridge.py の NUMBERS と合わせる */
#define TAB_W           116     /* 右上のタブ「メイン」「サイド 1」… と＋ */
#define TAB_H           44
#define TAB_GAP         8
#define ADD_W           56
#define TABS_W          688     /* サイドのタブに使える幅。数で割った幅より名前が長ければ、切って … にする */
#define TAB_MAX_W       300
#define TAB_PAD         18
#define RENAME_W        180
#define NAME_BYTES      164     /* muse_bridge.py の NAME_MAX（40 字）× 4 バイト */
#define TITLE_PX        52
#define MIC_W           26      /* 声の印と、字までの間 */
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
#define COLOR_SIDE      lv_color_hex(0x2ABBA7)  /* サイドチャットの線 */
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
static lv_obj_t *input, *lbl_status, *btn_stop, *btn_talk;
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
static bool talk_by_key;
static int chat;                                /* いまの会話。メインは 0、サイドは 1 から */
static bool has_side[SIDES_MAX + 1];
static char names[SIDES_MAX + 1][NAME_BYTES];
static enum { MENU_NONE, MENU_PICK, MENU_NAME, MENU_FORGET } menu;     /* タブの代わりに出しているもの */
static int menu_of;                             /* そのサイドの番号 */
static char *draft;                             /* 名前を打つ間、よけておく打ちかけの文 */
static lv_obj_t *tabs[SIDES_MAX + 1], *btn_add, *lbl_menu, *btn_rename, *btn_yes, *btn_keep;
static bool talking, hearing, leaving;          /* 録音中、音が届き始めた、指がボタンの外にある */
static float talk_level;
static older_t older;
static int older_failed_at;         /* 読めなかったときに見ていた点。ここから動くまで、読み直さない */
static bool pressed, dragging, dragged, sliding;   /* sliding：離したあと、点が止まるまで */
static lv_point_t press_at;
static float drag_base, drag_focus, drag_shown, drag_speed;   /* 見ている所。点の番号で、途中は小数 */
static int drag_x;
static uint32_t drag_ms;
static int talk_seconds;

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

/* ハングル。声を韓国語と聞き違えることがある。日本語のフォントには無いので、あれば足す */
#if defined(_WIN32)
#define FONT_HANGUL "C:\\Windows\\Fonts\\malgun.ttf"
#else
#define FONT_HANGUL "/usr/share/fonts/truetype/nanum/NanumGothic.ttf"   /* apt install fonts-nanum */
#endif

/* 読んだ中身はフォントが使い続けるので解放しない */
static void *read_font(const char *path, size_t *size_out)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    void *data = NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && (unsigned long)size <= FONT_MAX_BYTES) {
        data = malloc((size_t)size);
        if (data && fread(data, 1, (size_t)size, f) != (size_t)size) {
            free(data);
            data = NULL;
        }
    }
    fclose(f);
    *size_out = (size_t)size;
    return data;
}

static const lv_font_t *hangul_font(void)
{
    size_t size;
    void *data = read_font(FONT_HANGUL, &size);
    lv_font_t *font = data ? lv_tiny_ttf_create_data(data, size, TEXT_PX) : NULL;
    if (!font) {
        free(data);
        return &lv_font_montserrat_20;
    }
    font->fallback = &lv_font_montserrat_20;
    return font;
}

static bool fonts_from_file(const char *path)
{
    size_t size;
    void *data = read_font(path, &size);
    if (!data)
        return false;
    lv_font_t *text = lv_tiny_ttf_create_data(data, size, TEXT_PX);
    lv_font_t *title = lv_tiny_ttf_create_data(data, size, TITLE_PX);
    if (!text || !title) {
        free(data);
        return false;
    }
    text->fallback = hangul_font();
    title->fallback = &lv_font_montserrat_40;
    font_text = text;
    font_title = title;
    return true;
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

/* フォントに無い字（四角になる）の番号を、記録に出す。文そのものは出さない */
static void note_missing(const char *text)
{
    static uint32_t noted[32];
    static int n;
    lv_font_glyph_dsc_t g;
    const unsigned char *s = (const unsigned char *)text;
    while (*s) {
        uint32_t c = *s < 0x80 ? *s : *s < 0xE0 ? *s & 0x1F : *s < 0xF0 ? *s & 0x0F : *s & 0x07;
        for (s++; (*s & 0xC0) == 0x80; s++)
            c = c << 6 | (*s & 0x3F);
        if (c < 0x20 || (lv_font_get_glyph_dsc(font_text, &g, c, 0) && !g.is_placeholder))
            continue;
        int k = 0;
        while (k < n && noted[k] != c)
            k++;
        if (k < n || n == (int)(sizeof noted / sizeof noted[0]))
            continue;
        noted[n++] = c;
        fprintf(stderr, "muse: no glyph for U+%04X\n", (unsigned)c);
    }
}

/* 依頼の字。声で頼んだものは、頭にマイクの印を付ける（印は label の子。make_request で作る） */
static void set_request(lv_obj_t *label, const road_point_t *p)
{
    bool spoken = p && p->spoken;
    lv_obj_set_style_pad_left(label, spoken ? MIC_W : 0, 0);
    lv_obj_set_hidden(lv_obj_get_child(label, 0), !spoken);
    set_line(label, p ? p->request : "");
}

static lv_obj_t *make_request(lv_obj_t *parent, int x, int y, int w)
{
    lv_obj_t *label = make_line(parent, COLOR_DIM, x, y, w);
    lv_obj_t *mic = make_box(label, -MIC_W, 0, MIC_W, TEXT_PX + 4);
    lv_obj_set_style_radius(make_fill(mic, 5, 2, 8, 13, COLOR_DIM), 4, 0);
    lv_obj_t *cup = make_box(mic, 1, 5, 16, 14);        /* 下半分の丸い受け */
    lv_obj_set_style_radius(cup, 8, 0);
    lv_obj_set_style_border_width(cup, 2, 0);
    lv_obj_set_style_border_color(cup, COLOR_DIM, 0);
    lv_obj_set_style_border_side(cup, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT | LV_BORDER_SIDE_BOTTOM, 0);
    make_fill(mic, 8, 19, 2, 3, COLOR_DIM);
    make_fill(mic, 4, 22, 10, 2, COLOR_DIM);
    lv_obj_set_hidden(mic, true);
    return label;
}

static lv_color_t road_color(void)
{
    return chat ? COLOR_SIDE : COLOR_LINE;
}

/* ---- 道 ---- */

static float place_x(int i, int here)
{
    int last = road_count() - 1;
    if (i <= here)
        return (float)(HERE_X - (here - i) * STEP_X);
    /* 新しい点は右端に寄せる。収まらないときは、近い点から同じ間隔で並べ、遠い（新しい）ほうを画面の外へ見切れさせる */
    return (float)LV_MAX(HERE_X + 60 + (i - here - 1) * LATER_X, SCREEN_W - MARGIN - (last - i) * LATER_X);
}

static float target_x(int i)
{
    return place_x(i, selected);
}

/* ドラッグの途中の位置。端より先へは、少しだけ動く */
static float drag_place(int i)
{
    int last = road_count() - 1;
    float f = drag_focus;
    if (f <= 0)
        return place_x(i, 0) - f * 0.3f * STEP_X;
    if (f >= (float)last)
        return place_x(i, last) - (f - (float)last) * 0.3f * STEP_X;
    int s = (int)f;
    float a = place_x(i, s);
    return a + (place_x(i, s + 1) - a) * (f - (float)s);
}

static void draw_road(bool sway_only)
{
    static stroke_dot_t dots[DOTS_MAX];
    int n = 0, count = road_count(), last = count - 1;
    stroke_scene_t s = { .end = HERE_X, .dots = dots };
    if (count == 0) {
        dots[n++] = (stroke_dot_t){ HERE_X, 14, COLOR_TEXT };
        s.sway_to = HERE_X;
        s.sway = sway;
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
            if (pos[i] > -20 && pos[i] < SCREEN_W + 20)
                dots[n++] = (stroke_dot_t){ pos[i], i == selected ? 14.0f : 11.0f,
                                            i == selected ? COLOR_TEXT : road_color() };
    }
    s.dot_count = n;
    stroke_draw(&s, sway_only);
    if (!sway_only && !full) {
        /* ドラッグの間は、依頼と答えも点と一緒に動く */
        int x = HERE_X + TEXT_DX + ((dragging || sliding) && count > 0 ? (int)pos[selected] - HERE_X : 0);
        lv_obj_set_x(lbl_request, x);
        lv_obj_set_x(panel, x);
    }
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
    if (talking && leaving)
        snprintf(line, sizeof line, "離すと、送らずにやめる");
    else if (talking && !hearing)
        snprintf(line, sizeof line, "マイクを開いています");
    else if (talking)
        snprintf(line, sizeof line, "聞いています  %d:%02d   %s", talk_seconds / 60, talk_seconds % 60,
                 talk_by_key ? "Enter 送る   ` やめる" : "離すと送る   ずらすとやめる");
    else if (menu == MENU_FORGET)
        snprintf(line, sizeof line, "会話は Muse に残ります   Enter 外す   ` やめる");
    else if (menu == MENU_PICK)
        snprintf(line, sizeof line, "R 名前を変える   D 外す   ` やめる");
    else if (muse_ime_hint())
        snprintf(line, sizeof line, "%s", muse_ime_hint());
    else if (menu == MENU_NAME)
        snprintf(line, sizeof line, "サイドの名前を打つ   Enter 決める   ` やめる");
    else if (asking)
        snprintf(line, sizeof line, "答えを待っています");
    else if (working)
        snprintf(line, sizeof line, act.next ? "%s   ` 止める" : "%s   ` 待つのをやめる", status);
    else if (!online)
        snprintf(line, sizeof line, "%s", offline_reason);
    else if (full)
        snprintf(line, sizeof line, "Space 続き   ` 戻る");
    else if (road_count() == 0 && older == OLDER_HIDDEN)
        snprintf(line, sizeof line, "これまでのサイドは、スマホの Muse アプリで   Enter 送る");
    else if (road_count() == 0)
        snprintf(line, sizeof line, act.next ? "Ctrl+N でデモを始める   Esc 終わる" : "Enter 送る   Esc 終わる");
    else if (selected == 0 && older == OLDER_READING)
        snprintf(line, sizeof line, "もっと前の会話を読んでいます");
    else if (selected == 0 && older == OLDER_FAILED)
        snprintf(line, sizeof line, "もっと前の会話は、いま読めません");
    else if (selected == 0 && older == OLDER_HIDDEN)
        snprintf(line, sizeof line, "これより前のサイドは、スマホの Muse アプリで");
    else if (selected == 0 && older == OLDER_END && road_count() > 1)
        snprintf(line, sizeof line, "ここより前は、スマホの Muse アプリで   Tab 次");
    else if (selected < road_count() - 1)
        snprintf(line, sizeof line, "Shift+Tab 前   Tab 次   Space 続き   Enter 広げる");
    else
        snprintf(line, sizeof line, "Shift+Tab 前   Space 続き   Enter 広げる%s", act.next ? "   Ctrl+N デモ" : "");
    lv_label_set_text(lbl_status, line);
    lv_obj_set_hidden(btn_stop, !working || talking || menu != MENU_NONE);
    lv_obj_set_hidden(btn_talk, !act.talk);
    lv_obj_set_style_bg_color(btn_talk, !talking ? COLOR_BUTTON : leaving ? COLOR_FAILED : COLOR_ALLOW, 0);
    lv_obj_set_style_opa(btn_talk, talking || (online && !working) ? LV_OPA_COVER : LV_OPA_40, 0);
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

static void set_side_tab(int i, int max_w)
{
    lv_obj_t *label = lv_obj_get_child(tabs[i], 0);
    const char *name = names[i][0] ? names[i] : "新規";
    lv_point_t size;
    lv_text_get_size(&size, name, font_text, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = LV_CLAMP(TAB_W, size.x + 2 * TAB_PAD + 2, max_w);
    lv_obj_set_width(tabs[i], w);
    lv_obj_set_size(label, w - 2 * TAB_PAD, lv_font_get_line_height(font_text));
    lv_label_set_text(label, name);
}

/* 右の端から、＋、サイド、メインの順に置く。サイドを長押ししたら、代わりにそのサイドの操作を出す */
static void show_tabs(void)
{
    bool on = act.chat && !full, open = on && menu != MENU_NONE;
    int x = SCREEN_W - MARGIN - ADD_W, count = 0;
    for (int i = 1; i <= SIDES_MAX; i++)
        count += has_side[i];
    lv_obj_set_hidden(btn_add, !on || open);
    lv_obj_set_hidden(lbl_menu, !open);
    lv_obj_set_hidden(btn_rename, !open || menu != MENU_PICK);
    lv_obj_set_hidden(btn_yes, !open);
    lv_obj_set_hidden(btn_keep, !open);
    for (int i = SIDES_MAX; i >= 0; i--) {
        bool here = i == chat;
        lv_obj_set_hidden(tabs[i], !on || open || (i > 0 && !has_side[i]));
        if (i > 0 && !has_side[i])
            continue;
        if (i > 0)
            set_side_tab(i, LV_MIN(TABS_W / count, TAB_MAX_W));
        x -= lv_obj_get_style_width(tabs[i], 0) + TAB_GAP;
        lv_obj_set_x(tabs[i], x);
        lv_obj_set_style_bg_color(tabs[i], here ? road_color() : COLOR_BUTTON, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(tabs[i], 0), here && i > 0 ? COLOR_BACK : COLOR_TEXT, 0);
    }
    if (open) {
        bool naming = menu == MENU_NAME;
        int left = SCREEN_W - MARGIN - 2 * TAB_W - TAB_GAP - (menu == MENU_PICK ? RENAME_W + TAB_GAP : 0);
        lv_label_set_text(lv_obj_get_child(btn_yes, 0), naming ? "決める" : "外す");
        lv_obj_set_style_bg_color(btn_yes, naming ? COLOR_SIDE : menu == MENU_FORGET ? COLOR_FAILED : COLOR_BUTTON, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(btn_yes, 0), menu == MENU_PICK ? COLOR_TEXT : COLOR_BACK, 0);
        lv_obj_set_x(lbl_menu, left - 16 - lv_obj_get_style_width(lbl_menu, 0));
        lv_label_set_text_fmt(lbl_menu, "%s%s", menu == MENU_FORGET ? "外す？  " : "",
                              names[menu_of][0] ? names[menu_of] : "新規");
        x = LV_MIN(x, left - 16 - lv_obj_get_style_width(lbl_menu, 0));
    }
    if (act.chat)
        lv_obj_set_width(lbl_request, x - 20 - HERE_X - TEXT_DX);
}

static void show_all(void)
{
    const road_point_t *p = road_at(selected);
    bool approval_here = asking && selected == road_count() - 1;
    lv_obj_set_hidden(lbl_start, p != NULL);
    lv_obj_set_hidden(road_box, full);
    lv_obj_set_hidden(panel, !p || approval_here);
    lv_obj_set_hidden(approval_box, !approval_here);
    show_tabs();
    if (full) {
        lv_obj_set_pos(panel, FULL_X, 24);
        lv_obj_set_size(panel, SCREEN_W - 2 * FULL_X, FULL_H);
    } else {
        lv_obj_set_pos(panel, HERE_X + TEXT_DX, PANEL_Y);
        lv_obj_set_size(panel, PANEL_W - TEXT_DX, PANEL_H);
    }
    set_request(lbl_request, p);
    for (int k = 0; k < PAST_MAX; k++) {
        const road_point_t *q = road_at(selected - 1 - k);
        char head[ROAD_NAME_MAX + 80] = "";
        if (q)
            road_heading(q, head, sizeof head);
        set_request(past_request[k], q);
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

static void end_drag(void)
{
    dragging = pressed = sliding = false;
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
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

static void start_talk(void)
{
    if (working)
        muse_view_notice("まだ作業中です。終わってから話せます");
    else if (!online)
        muse_view_notice("まだつながっていないので、話せません");
    else
        act.talk();
}

static void change_chat(int to)
{
    if (talking || to == chat)
        return;
    if (working)
        muse_view_notice("まだ作業中です。終わってから切り替えられます");
    else if (!act.chat(to))
        muse_view_notice("まだつながっていないので、切り替えられません");
}

static int next_chat(void)
{
    for (int i = chat + 1; i <= SIDES_MAX; i++)
        if (has_side[i])
            return i;
    /* メインにいて、サイドがまだ 1 つも無ければ、新しく始める */
    return chat == 0 ? MUSE_CHAT_NEW : 0;
}

/* 日本語の打ちかけを確定してから、欄の中身を入れ替える */
static void swap_input(const char *text)
{
    for (int i = 0; i < 3 && muse_ime_composing(); i++)
        muse_ime_key(KEYS_ENTER);
    lv_textarea_set_text(input, text);
}

static void open_menu(int number, int what)
{
    if (talking)
        return;
    menu_of = number;
    menu = what;
    if (what == MENU_NAME) {
        for (int i = 0; i < 3 && muse_ime_composing(); i++)
            muse_ime_key(KEYS_ENTER);
        const char *now = lv_textarea_get_text(input);
        size_t size = strlen(now) + 1;
        free(draft);
        draft = malloc(size);
        if (draft)
            memcpy(draft, now, size);
        swap_input(names[number]);
        lv_textarea_set_placeholder_text(input, "サイドの名前");
    }
    show_tabs();
    show_status();
}

static void end_menu(bool yes)
{
    int was = menu;
    char name[NAME_BYTES * 2] = "";
    if (was == MENU_NONE)
        return;
    if (was == MENU_NAME) {
        for (int i = 0; i < 3 && muse_ime_composing(); i++)
            muse_ime_key(KEYS_ENTER);
        snprintf(name, sizeof name, "%s", lv_textarea_get_text(input));
        swap_input(draft ? draft : "");
        lv_textarea_set_placeholder_text(input, "次の依頼を打つ");
        free(draft);
        draft = NULL;
    }
    menu = MENU_NONE;
    show_tabs();
    show_status();
    if (!yes)
        return;
    if (was == MENU_NAME) {
        if (name[strspn(name, " ")] && !act.rename(menu_of, name))
            muse_view_notice("名前を変えられませんでした");
    } else if (working) {
        muse_view_notice("まだ作業中です。終わってから外せます");
    } else if (!act.forget(menu_of)) {
        muse_view_notice("まだつながっていないので、外せません");
    }
}

static void tab_event(lv_event_t *e)
{
    int number = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED)
        change_chat(number);
    else if (number > 0)
        open_menu(number, MENU_PICK);
}

static void menu_clicked(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target_obj(e);
    if (btn == btn_rename)
        open_menu(menu_of, MENU_NAME);
    else if (btn == btn_yes && menu == MENU_PICK)
        open_menu(menu_of, MENU_FORGET);
    else
        end_menu(btn == btn_yes);
}

static lv_obj_t *make_tab(lv_obj_t *parent, const char *text, int w, int number)
{
    lv_obj_t *btn = make_fill(parent, SCREEN_W - MARGIN - w, 8, w, TAB_H, COLOR_BUTTON);
    lv_obj_set_style_radius(btn, TAB_H / 2, 0);
    lv_obj_set_clickable(btn, true);
    lv_obj_add_event_cb(btn, tab_event, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)number);
    lv_obj_add_event_cb(btn, tab_event, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)number);
    lv_obj_t *label = make_label(btn, font_text, COLOR_TEXT);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return btn;
}

static void talk_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (code == LV_EVENT_PRESSED) {
        leaving = false;
        if (!talking) {
            talk_by_key = false;
            start_talk();
        }
    } else if (code == LV_EVENT_PRESSING && talking && indev) {
        lv_point_t p;
        lv_area_t a;
        lv_indev_get_point(indev, &p);
        lv_obj_get_coords(btn_talk, &a);
        bool away = p.x < a.x1 - TALK_AWAY || p.x > a.x2 + TALK_AWAY || p.y < a.y1 - TALK_AWAY;
        if (away != leaving) {
            leaving = away;
            show_status();
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && talking) {
        act.talk_end(code == LV_EVENT_RELEASED && !leaving);
    }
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

/* 横のドラッグ。線の帯でも、過去の見出しでも、答えの上でも始められる（答えの縦の動きは、これまでどおり送る） */
static void drag_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (code == LV_EVENT_PRESSED && indev) {
        lv_indev_get_point(indev, &press_at);
        pressed = !full && !asking && road_count() > 0;
        dragged = dragging = false;
        return;
    }
    if (code == LV_EVENT_PRESSING && pressed && indev) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        uint32_t now = lv_tick_get();
        if (!dragging) {
            int dx = LV_ABS(p.x - press_at.x), dy = LV_ABS(p.y - press_at.y);
            if (lv_indev_get_scroll_obj(indev) || dy > DRAG_START * 2)
                pressed = false;            /* 縦に送っている */
            if (!pressed || dx < DRAG_START || dx < dy)
                return;
            dragging = dragged = true;
            sliding = false;
            press_at = p;                   /* 動き始めに跳ばないように、ここから数える */
            drag_base = drag_focus = drag_shown = (float)selected;
            drag_speed = 0;
            drag_x = p.x;
            drag_ms = now;
            lv_obj_set_scroll_dir(panel, LV_DIR_NONE);
        }
        uint32_t dt = now - drag_ms;
        if (dt > 0) {
            drag_speed += ((float)(p.x - drag_x) / (float)dt - drag_speed) * 0.5f;
            drag_x = p.x;
            drag_ms = now;
        }
        drag_focus = drag_base - (float)(p.x - press_at.x) / STEP_X;
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        pressed = false;
        if (!dragging)
            return;
        int to = (int)lroundf(drag_focus), from = (int)lroundf(drag_base);
        if (lv_tick_elaps(drag_ms) < 80 && fabsf(drag_speed) > FLICK_SPEED && to == from)
            to += drag_speed > 0 ? -1 : 1;
        end_drag();
        select_point(LV_CLAMP(0, to, road_count() - 1));
        sliding = true;
        draw_road(false);
        show_status();
    }
}

static void add_drag(lv_obj_t *obj)
{
    lv_obj_set_press_lock(obj, true);
    lv_obj_add_event_cb(obj, drag_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(obj, drag_event, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(obj, drag_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(obj, drag_event, LV_EVENT_PRESS_LOST, NULL);
}

/* 線の帯に触れたら、いちばん近い点へ、過去の見出しに触れたら、その点へ移る */
static void road_clicked(lv_event_t *e)
{
    (void)e;
    lv_point_t p;
    lv_indev_t *indev = lv_indev_active();
    if (!indev || dragged)
        return;
    lv_indev_get_point(indev, &p);
    int best = -1;
    if (p.y >= PANEL_Y) {
        for (int i = 0; i < selected; i++)
            if (pos[i] + TEXT_DX <= (float)p.x && (float)p.x < pos[i] + STEP_X - 30)
                best = i;
        select_point(best);
        return;
    }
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
    lv_obj_set_clickable(line, false);
    lv_obj_set_clickable(road_box, true);
    lv_obj_add_event_cb(road_box, road_clicked, LV_EVENT_CLICKED, NULL);
    add_drag(road_box);
    stroke_set_sway(sway_px, sway_speed);
    lbl_request = make_request(road_box, HERE_X + TEXT_DX, REQUEST_Y, PANEL_W - TEXT_DX);
    for (int k = 0; k < PAST_MAX; k++) {
        past_request[k] = make_request(road_box, -STEP_X, PANEL_Y + 2, STEP_X - 30);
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
    add_drag(panel);
    lbl_answer = make_label(panel, font_text, COLOR_TEXT);
    lv_obj_set_width(lbl_answer, LV_PCT(100));
    lv_obj_set_style_text_line_space(lbl_answer, LINE_SPACE, 0);

    build_approval(screen);

    make_fill(screen, MARGIN, FOOT_Y, SCREEN_W - 2 * MARGIN, 2, COLOR_RULE);
    input = lv_textarea_create(screen);
    int input_x = act.talk ? TALK_X + TALK_W + 6 : MARGIN + 66;
    lv_obj_set_pos(input, input_x, FOOT_Y + 8);
    lv_obj_set_size(input, INPUT_END - input_x, 56);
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

    btn_talk = make_button(screen, "話す", COLOR_BUTTON, TALK_X, FOOT_Y + 7, TALK_W, 48, talk_event, NULL);
    lv_obj_set_press_lock(btn_talk, true);      /* 指がずれても、離すまでこのボタンのもの */
    lv_obj_set_ext_click_area(btn_talk, 5);     /* 隣の A / あ と重ならない広さ */
    lv_obj_add_event_cb(btn_talk, talk_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(btn_talk, talk_event, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(btn_talk, talk_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(btn_talk, talk_event, LV_EVENT_PRESS_LOST, NULL);

    for (int i = 0; i <= SIDES_MAX; i++) {
        tabs[i] = make_tab(screen, "メイン", TAB_W, i);
        if (i > 0) {
            lv_label_set_long_mode(lv_obj_get_child(tabs[i], 0), LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_align(lv_obj_get_child(tabs[i], 0), LV_TEXT_ALIGN_CENTER, 0);
        }
    }
    btn_add = make_tab(screen, LV_SYMBOL_PLUS, ADD_W, MUSE_CHAT_NEW);
    lv_obj_set_style_text_font(lv_obj_get_child(btn_add, 0), &lv_font_montserrat_20, 0);
    lbl_menu = make_line(screen, COLOR_TEXT, 0, 17, 300);
    lv_obj_set_style_text_align(lbl_menu, LV_TEXT_ALIGN_RIGHT, 0);
    int menu_x = SCREEN_W - MARGIN - TAB_W;
    btn_keep = make_button(screen, "やめる", COLOR_BUTTON, menu_x, 8, TAB_W, TAB_H, menu_clicked, NULL);
    menu_x -= TAB_W + TAB_GAP;
    btn_yes = make_button(screen, "外す", COLOR_BUTTON, menu_x, 8, TAB_W, TAB_H, menu_clicked, NULL);
    menu_x -= RENAME_W + TAB_GAP;
    btn_rename = make_button(screen, "名前を変える", COLOR_BUTTON, menu_x, 8, RENAME_W, TAB_H, menu_clicked, NULL);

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
    /* 話している間は、声の大きさで線の先が揺れる */
    float goal = talking ? talk_level : working && !asking ? 1.0f : 0.0f;
    if (sway != goal) {
        sway += (goal - sway) * LV_MIN(1.0f, (float)dt * (talking ? 0.012f : 0.003f));
        if (fabsf(goal - sway) < 0.01f)
            sway = goal;
    }
    bool settling = sway != goal || sway > 0;
    if (act.older && road_count() > 0 && road_count() < ROAD_POINTS_MAX && selected < OLDER_NEAR &&
        !(older == OLDER_FAILED && selected == older_failed_at))
        act.older();
    if (dragging) {
        int near = LV_CLAMP(0, (int)lroundf(drag_focus), road_count() - 1);
        for (int i = 0; i < road_count(); i++)
            pos[i] = drag_place(i);
        if (near != selected) {
            select_point(near);
        } else if (drag_focus != drag_shown) {
            draw_road(false);
        } else if (settling && now - sway_ms >= SWAY_FRAME_MS) {
            stroke_advance((float)LV_MIN(now - sway_ms, 100) / 1000.0f);
            sway_ms = now;
            draw_road(sway > 0);
        }
        drag_shown = drag_focus;
        return;
    }
    if (move_points()) {
        stroke_advance((float)LV_MIN(dt, 50) / 1000.0f);
        sway_ms = now;
        if (!full)
            draw_road(false);
    } else if (sliding) {
        sliding = false;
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
    if (!stay || dragging)
        end_drag();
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

void muse_view_past(const char *request, const char *answer, bool spoken)
{
    bool first = road_count() == 0;
    if (!road_insert(request, answer, spoken))
        return;
    memmove(&pos[1], &pos[0], (ROAD_POINTS_MAX - 1) * sizeof pos[0]);
    selected = first ? 0 : selected + 1;    /* 見ている点は変えない */
    drag_base += 1;
    drag_focus += 1;
    drag_shown += 1;
    pos[0] = first ? HERE_X : pos[1] - STEP_X;
    show_all();
}

void muse_view_chats(const char *sides)
{
    memset(has_side, 0, sizeof has_side);
    while (*sides) {
        size_t n = strcspn(sides, "\x1e");
        int i = *sides - '0';
        if (i >= 1 && i <= SIDES_MAX) {
            has_side[i] = true;
            snprintf(names[i], NAME_BYTES, "%.*s", n > 2 ? (int)n - 2 : 0, sides + LV_MIN(n, 2));
            note_missing(names[i]);
        }
        sides += n + (sides[n] != '\0');
    }
    show_tabs();
}

void muse_view_chat(int number)
{
    end_menu(false);
    end_drag();
    road_clear();
    selected = 0;
    chat = LV_CLAMP(0, number, SIDES_MAX);
    working = asking = full = false;
    follow = true;
    older = OLDER_IDLE;
    stroke_set_color(road_color());
    lv_obj_set_style_border_color(input, road_color(), LV_PART_CURSOR | LV_STATE_FOCUSED);
    show_all();
}

/* 選択肢は、答えの終わりに並べて見せる（答えは、打つか話して返す） */
void muse_view_options(const char *labels)
{
    if (!*labels || road_count() == 0)
        return;
    muse_view_text_end();
    muse_view_text("選択肢： ");
    while (*labels) {
        char one[200];
        size_t n = strcspn(labels, "\x1e");
        snprintf(one, sizeof one, "%.*s%s", (int)LV_MIN(n, 190), labels, labels[n] ? " / " : "");
        muse_view_text(one);
        labels += n + (labels[n] != '\0');
    }
    muse_view_text_end();
}

void muse_view_older(older_t state)
{
    older = state;
    older_failed_at = selected;
    show_status();
}

void muse_view_spoken(void)
{
    road_spoken();
    show_all();
}

void muse_view_request(const char *request)
{
    road_request(request);
    note_missing(request);
    show_all();
}

void muse_view_talk(bool on, bool hear, float level, int seconds)
{
    if (on && menu != MENU_NONE)
        end_menu(false);
    bool changed = on != talking || hear != hearing || seconds != talk_seconds;
    if (on != talking)
        leaving = false;
    talking = on;
    hearing = hear;
    talk_level = level;
    talk_seconds = seconds;
    if (changed)
        show_status();
}

void muse_view_notice(const char *text)
{
    lv_label_set_text(lbl_status, text);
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
    end_drag();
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

/* 名前を打っている間のキー。依頼の欄を借りているので、日本語もそのまま打てる */
static void name_key(uint32_t key)
{
    uint32_t k = KEYS_KEY(key);
    if (!muse_ime_composing() && (k == KEYS_ESC || k == '`')) {
        end_menu(false);
        return;
    }
    if (muse_ime_key(key) || (key & KEYS_CTRL))
        return;
    if (k == KEYS_ENTER)
        end_menu(true);
    else if (k == KEYS_BACKSPACE)
        lv_textarea_delete_char(input);
    else if (k == KEYS_LEFT)
        lv_textarea_cursor_left(input);
    else if (k == KEYS_RIGHT)
        lv_textarea_cursor_right(input);
    else if (k >= 0x20 && k <= 0x7E)
        lv_textarea_add_char(input, k);
}

void muse_view_key(uint32_t key)
{
    bool ctrl = (key & KEYS_CTRL) != 0;
    uint32_t k = KEYS_KEY(key);
    bool arrow = k == KEYS_UP || k == KEYS_DOWN || k == KEYS_LEFT || k == KEYS_RIGHT;
    bool empty = lv_textarea_get_text(input)[0] == '\0';
    if (talking) {
        if ((ctrl && k == 't') || k == KEYS_ENTER)
            act.talk_end(true);
        else if (k == KEYS_ESC || k == '`')
            act.talk_end(false);
        return;
    }
    if (menu == MENU_PICK) {
        if (k == 'r' || k == 'R')
            open_menu(menu_of, MENU_NAME);
        else if (k == 'd' || k == 'D')
            open_menu(menu_of, MENU_FORGET);
        else
            end_menu(false);
        return;
    }
    if (menu == MENU_FORGET) {
        end_menu(k == KEYS_ENTER || k == 'y' || k == 'Y');
        return;
    }
    if (menu == MENU_NAME) {
        name_key(key);
        return;
    }
    if (ctrl && k == 't' && act.talk && !asking && !muse_ime_composing()) {
        talk_by_key = true;
        start_talk();
        return;
    }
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
        else if (act.chat && !asking && k == 's')
            change_chat(next_chat());
        else if (act.chat && !asking && k == 'd' && chat > 0)
            open_menu(chat, MENU_FORGET);
        else if (act.chat && !asking && k == 'r' && chat > 0)
            open_menu(chat, MENU_NAME);
        else if (act.chat && !asking && k == 'n')
            change_chat(MUSE_CHAT_NEW);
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
