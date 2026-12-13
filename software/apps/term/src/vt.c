#include "vt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PARAMS 24
#define OSC_MAX    512

enum { DS_GROUND, DS_ESC, DS_ESC_INTER, DS_CSI, DS_OSC, DS_STRING };
enum { CS_ASCII = 0, CS_GRAPHICS = 1 };     /* G0・G1 の字の集まり */

typedef struct {
    int x, y;
    bool wrapnext, origin;
    vt_cell_t pen;
    uint8_t g[2];
    int gl;
} saved_t;

struct vt {
    int cols, rows;
    vt_cell_t *cells[2];            /* 画面のセル（0 がふつうの画面、1 がもう 1 つの画面） */
    vt_cell_t **line[2];            /* 行の先頭。スクロールは、この並びを入れ替えるだけ */
    int screen;
    vt_cell_t *sb;                  /* 流れた行（輪）。sb_max × cols */
    int sb_max, sb_count, sb_next;
    unsigned long scrolled;

    int x, y;
    bool wrapnext;                  /* 右端に書いた。次の字の前に改行する（xterm と同じ遅らせる折り返し） */
    vt_cell_t pen;                  /* 次に書く字の飾り（ch は飾りだけ）と色 */
    saved_t saved[2];
    int top, bot;                   /* スクロールの範囲（両端を含む） */
    bool autowrap, origin, insert, app_cursor, cursor_visible, lnm;
    uint8_t *tabs;
    uint8_t g[2];
    int gl;
    uint32_t last_cp;               /* 直前に書いた字（REP） */

    /* 解読 */
    int state;
    int params[MAX_PARAMS];
    bool sub[MAX_PARAMS];           /* その数の前が ':'（38:2:… の色） */
    int nparams;
    bool have_digit;
    char priv;                      /* CSI の直後の ? > = < */
    char inter;                     /* 中間の字（ESC ( の '(' や CSI の ' '） */
    char osc[OSC_MAX];
    int osc_len;
    bool string_esc;                /* 文字列の中で ESC を見た（次が \ なら終わり） */
    uint32_t utf_cp;
    int utf_need;

    uint8_t *dirty;
    char title[128];
    vt_reply_fn reply;
    void *ctx;
};

/* ---- 字の幅 ---- */

typedef struct { uint32_t lo, hi; } range_t;

/* 全角（East Asian Width の W と F）。絵文字の範囲はおおまか */
static const range_t wide_ranges[] = {
    {0x1100, 0x115F}, {0x231A, 0x231B}, {0x2329, 0x232A}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0},
    {0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615}, {0x2648, 0x2653}, {0x267F, 0x267F},
    {0x2693, 0x2693}, {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE}, {0x26C4, 0x26C5},
    {0x26CE, 0x26CE}, {0x26D4, 0x26D4}, {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5},
    {0x26FA, 0x26FA}, {0x26FD, 0x26FD}, {0x2705, 0x2705}, {0x270A, 0x270B}, {0x2728, 0x2728},
    {0x274C, 0x274C}, {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797},
    {0x27B0, 0x27B0}, {0x27BF, 0x27BF}, {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55},
    {0x2E80, 0x303E}, {0x3041, 0x3096}, {0x309B, 0x33FF}, {0x3400, 0x4DBF}, {0x4E00, 0x9FFF},
    {0xA000, 0xA4CF}, {0xA960, 0xA97F}, {0xAC00, 0xD7A3}, {0xF900, 0xFAFF}, {0xFE10, 0xFE19},
    {0xFE30, 0xFE6F}, {0xFF00, 0xFF60}, {0xFFE0, 0xFFE6}, {0x16FE0, 0x16FE4}, {0x17000, 0x18AFF},
    {0x1B000, 0x1B2FF}, {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E},
    {0x1F191, 0x1F19A}, {0x1F200, 0x1F251}, {0x1F300, 0x1F320}, {0x1F32D, 0x1F335},
    {0x1F337, 0x1F37C}, {0x1F37E, 0x1F393}, {0x1F3A0, 0x1F3CA}, {0x1F3CF, 0x1F3D3},
    {0x1F3E0, 0x1F3F0}, {0x1F3F4, 0x1F3F4}, {0x1F3F8, 0x1F43E}, {0x1F440, 0x1F440},
    {0x1F442, 0x1F4FC}, {0x1F4FF, 0x1F53D}, {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567},
    {0x1F57A, 0x1F57A}, {0x1F595, 0x1F596}, {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F},
    {0x1F680, 0x1F6C5}, {0x1F6CC, 0x1F6CC}, {0x1F6D0, 0x1F6D2}, {0x1F6D5, 0x1F6D7},
    {0x1F6DC, 0x1F6DF}, {0x1F6EB, 0x1F6EC}, {0x1F6F4, 0x1F6FC}, {0x1F7E0, 0x1F7EB},
    {0x1F7F0, 0x1F7F0}, {0x1F90C, 0x1F93A}, {0x1F93C, 0x1F945}, {0x1F947, 0x1F9FF},
    {0x1FA70, 0x1FAFF}, {0x20000, 0x2FFFD}, {0x30000, 0x3FFFD},
};

/* 幅のない字（結合文字、ゼロ幅の空白、異体字セレクタなど）。前の字に重ねて描くことはせず、捨てる */
static const range_t zero_ranges[] = {
    {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x0610, 0x061A}, {0x064B, 0x065F},
    {0x0E31, 0x0E31}, {0x0E34, 0x0E3A}, {0x0E47, 0x0E4E}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF},
    {0x200B, 0x200F}, {0x202A, 0x202E}, {0x2060, 0x2064}, {0x20D0, 0x20FF}, {0x3099, 0x309A},
    {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0x1F3FB, 0x1F3FF}, {0xE0000, 0xE0FFF},
};

static bool in_ranges(uint32_t cp, const range_t *r, size_t n)
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cp < r[mid].lo)
            hi = mid;
        else if (cp > r[mid].hi)
            lo = mid + 1;
        else
            return true;
    }
    return false;
}

int vt_wcwidth(uint32_t cp)
{
    if (cp < 0x300)
        return 1;
    if (in_ranges(cp, zero_ranges, sizeof zero_ranges / sizeof zero_ranges[0]))
        return 0;
    if (in_ranges(cp, wide_ranges, sizeof wide_ranges / sizeof wide_ranges[0]))
        return 2;
    return 1;
}

/* DEC の罫線の字（ESC ( 0）を Unicode にする。0x5F〜0x7E */
static uint32_t dec_graphics(uint32_t c)
{
    static const uint16_t map[] = {
        0x00A0, 0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B,
        0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C,
        0x2524, 0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
    };
    if (c >= 0x5F && c <= 0x7E)
        return map[c - 0x5F];
    return c;
}

/* ---- セルと行 ---- */

static vt_cell_t blank(const vt_t *vt)
{
    /* 消した所は、いまの地の色にする（xterm の bce） */
    vt_cell_t c = { ' ', vt->pen.fg, vt->pen.bg };
    return c;
}

static void mark(vt_t *vt, int y0, int y1)
{
    for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < vt->rows; y++)
        vt->dirty[y] = 1;
}

static vt_cell_t *row(vt_t *vt, int y)
{
    return vt->line[vt->screen][y];
}

static void clear_cells(vt_t *vt, int y, int x0, int x1)
{
    if (x0 < 0)
        x0 = 0;
    if (x1 > vt->cols - 1)
        x1 = vt->cols - 1;
    vt_cell_t *r = row(vt, y);
    /* 全角の字を半分だけ消すときは、残る半分も消す */
    if (x0 > 0 && x0 <= x1 && (VT_ATTRS(r[x0].ch) & VT_ATTR_TAIL))
        x0--;
    if (x1 < vt->cols - 1 && x0 <= x1 && (VT_ATTRS(r[x1].ch) & VT_ATTR_WIDE))
        x1++;
    vt_cell_t b = blank(vt);
    for (int x = x0; x <= x1; x++)
        r[x] = b;
    vt->dirty[y] = 1;
}

/* x のセルに書く前に、そこにかかっている全角の字を消す */
static void break_wide(vt_t *vt, int y, int x)
{
    vt_cell_t *r = row(vt, y);
    if (x < 0 || x >= vt->cols)
        return;
    uint32_t a = VT_ATTRS(r[x].ch);
    vt_cell_t b = blank(vt);
    if ((a & VT_ATTR_TAIL) && x > 0)
        r[x - 1] = b;
    if ((a & VT_ATTR_WIDE) && x + 1 < vt->cols)
        r[x + 1] = b;
}

static void push_scrollback(vt_t *vt, const vt_cell_t *r)
{
    if (vt->sb_max <= 0)
        return;
    memcpy(vt->sb + (size_t)vt->sb_next * vt->cols, r, sizeof *r * (size_t)vt->cols);
    vt->sb_next = (vt->sb_next + 1) % vt->sb_max;
    if (vt->sb_count < vt->sb_max)
        vt->sb_count++;
    vt->scrolled++;
}

/* top〜bot の行を n 行上へ（下に空いた行ができる）。keep：画面のいちばん上から出た行を、流れた行に残す */
static void scroll_up_keep(vt_t *vt, int top, int bot, int n, bool keep)
{
    if (n <= 0 || top > bot)
        return;
    if (n > bot - top + 1)
        n = bot - top + 1;
    vt_cell_t **l = vt->line[vt->screen];
    for (int i = 0; i < n; i++) {
        vt_cell_t *first = l[top];
        if (keep && vt->screen == 0 && top == 0)
            push_scrollback(vt, first);
        memmove(&l[top], &l[top + 1], sizeof *l * (size_t)(bot - top));
        l[bot] = first;
    }
    for (int y = bot - n + 1; y <= bot; y++)
        clear_cells(vt, y, 0, vt->cols - 1);
    mark(vt, top, bot);
}

static void scroll_up(vt_t *vt, int top, int bot, int n)
{
    scroll_up_keep(vt, top, bot, n, true);
}

/* top〜bot の行を n 行下へ（上に空いた行ができる） */
static void scroll_down(vt_t *vt, int top, int bot, int n)
{
    if (n <= 0 || top > bot)
        return;
    if (n > bot - top + 1)
        n = bot - top + 1;
    vt_cell_t **l = vt->line[vt->screen];
    for (int i = 0; i < n; i++) {
        vt_cell_t *last = l[bot];
        memmove(&l[top + 1], &l[top], sizeof *l * (size_t)(bot - top));
        l[top] = last;
    }
    for (int y = top; y < top + n; y++)
        clear_cells(vt, y, 0, vt->cols - 1);
    mark(vt, top, bot);
}

static void linefeed(vt_t *vt)
{
    if (vt->y == vt->bot)
        scroll_up(vt, vt->top, vt->bot, 1);
    else if (vt->y < vt->rows - 1)
        vt->y++;
}

static void reverse_index(vt_t *vt)
{
    if (vt->y == vt->top)
        scroll_down(vt, vt->top, vt->bot, 1);
    else if (vt->y > 0)
        vt->y--;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void move_to(vt_t *vt, int x, int y)
{
    int lo = vt->origin ? vt->top : 0;
    int hi = vt->origin ? vt->bot : vt->rows - 1;
    vt->x = clampi(x, 0, vt->cols - 1);
    vt->y = clampi(y, lo, hi);
    vt->wrapnext = false;
}

static void erase_screen(vt_t *vt, int mode)
{
    if (mode == 0) {
        clear_cells(vt, vt->y, vt->x, vt->cols - 1);
        for (int y = vt->y + 1; y < vt->rows; y++)
            clear_cells(vt, y, 0, vt->cols - 1);
    } else if (mode == 1) {
        for (int y = 0; y < vt->y; y++)
            clear_cells(vt, y, 0, vt->cols - 1);
        clear_cells(vt, vt->y, 0, vt->x);
    } else if (mode == 2) {
        for (int y = 0; y < vt->rows; y++)
            clear_cells(vt, y, 0, vt->cols - 1);
    } else if (mode == 3 && vt->screen == 0) {
        vt->sb_count = 0;   /* 流れた行を消す（clear コマンド） */
        vt->sb_next = 0;
        mark(vt, 0, vt->rows - 1);
    }
}

static void save_cursor(vt_t *vt)
{
    saved_t *s = &vt->saved[vt->screen];
    s->x = vt->x;
    s->y = vt->y;
    s->wrapnext = vt->wrapnext;
    s->origin = vt->origin;
    s->pen = vt->pen;
    s->g[0] = vt->g[0];
    s->g[1] = vt->g[1];
    s->gl = vt->gl;
}

static void restore_cursor(vt_t *vt)
{
    saved_t *s = &vt->saved[vt->screen];
    vt->pen = s->pen;
    vt->origin = s->origin;
    vt->g[0] = s->g[0];
    vt->g[1] = s->g[1];
    vt->gl = s->gl;
    vt->x = clampi(s->x, 0, vt->cols - 1);
    vt->y = clampi(s->y, 0, vt->rows - 1);
    vt->wrapnext = s->wrapnext;
}

static void set_alt_screen(vt_t *vt, bool on, bool save, bool clear)
{
    if ((vt->screen == 1) == on)
        return;
    if (on) {
        if (save)
            save_cursor(vt);
        vt->screen = 1;
        if (clear)
            for (int y = 0; y < vt->rows; y++)
                clear_cells(vt, y, 0, vt->cols - 1);
    } else {
        if (clear)
            for (int y = 0; y < vt->rows; y++)
                clear_cells(vt, y, 0, vt->cols - 1);
        vt->screen = 0;
        if (save)
            restore_cursor(vt);
    }
    mark(vt, 0, vt->rows - 1);
}

static void reset(vt_t *vt)
{
    vt->pen.ch = 0;
    vt->pen.fg = VT_COLOR_DEFAULT;
    vt->pen.bg = VT_COLOR_DEFAULT;
    vt->screen = 1;
    for (int y = 0; y < vt->rows; y++)
        clear_cells(vt, y, 0, vt->cols - 1);
    vt->screen = 0;
    for (int y = 0; y < vt->rows; y++)
        clear_cells(vt, y, 0, vt->cols - 1);
    vt->x = vt->y = 0;
    vt->wrapnext = false;
    vt->top = 0;
    vt->bot = vt->rows - 1;
    vt->autowrap = true;
    vt->origin = vt->insert = vt->app_cursor = vt->lnm = false;
    vt->cursor_visible = true;
    vt->g[0] = vt->g[1] = CS_ASCII;
    vt->gl = 0;
    for (int x = 0; x < vt->cols; x++)
        vt->tabs[x] = (x % 8) == 0 && x > 0;
    save_cursor(vt);
    vt->saved[1] = vt->saved[0];
    vt->title[0] = '\0';
    vt->state = DS_GROUND;
    vt->utf_need = 0;
}

vt_t *vt_new(int cols, int rows, int scrollback, vt_reply_fn reply, void *ctx)
{
    if (cols < 2 || rows < 1)
        return NULL;
    vt_t *vt = calloc(1, sizeof *vt);
    if (!vt)
        return NULL;
    vt->cols = cols;
    vt->rows = rows;
    vt->sb_max = scrollback > 0 ? scrollback : 0;
    vt->reply = reply;
    vt->ctx = ctx;
    for (int s = 0; s < 2; s++) {
        vt->cells[s] = calloc((size_t)cols * rows, sizeof(vt_cell_t));
        vt->line[s] = calloc((size_t)rows, sizeof(vt_cell_t *));
    }
    vt->sb = vt->sb_max ? calloc((size_t)cols * vt->sb_max, sizeof(vt_cell_t)) : NULL;
    vt->tabs = calloc((size_t)cols, 1);
    vt->dirty = calloc((size_t)rows, 1);
    if (!vt->cells[0] || !vt->cells[1] || !vt->line[0] || !vt->line[1] || !vt->tabs || !vt->dirty
        || (vt->sb_max && !vt->sb)) {
        vt_free(vt);
        return NULL;
    }
    for (int s = 0; s < 2; s++)
        for (int y = 0; y < rows; y++)
            vt->line[s][y] = vt->cells[s] + (size_t)y * cols;
    reset(vt);
    return vt;
}

void vt_free(vt_t *vt)
{
    if (!vt)
        return;
    for (int s = 0; s < 2; s++) {
        free(vt->cells[s]);
        free(vt->line[s]);
    }
    free(vt->sb);
    free(vt->tabs);
    free(vt->dirty);
    free(vt);
}

/* ---- 字を書く ---- */

static void put_char(vt_t *vt, uint32_t cp)
{
    if (vt->g[vt->gl] == CS_GRAPHICS && cp < 0x80)
        cp = dec_graphics(cp);
    int w = vt_wcwidth(cp);
    if (w == 0)
        return;
    if (w > vt->cols)
        return;
    if (vt->wrapnext && vt->autowrap) {
        vt->x = 0;
        linefeed(vt);
    }
    vt->wrapnext = false;
    if (w == 2 && vt->x == vt->cols - 1) {
        /* 右端に全角の字が入らない：その 1 セルを空けて、次の行に書く */
        if (!vt->autowrap)
            return;
        clear_cells(vt, vt->y, vt->x, vt->x);
        vt->x = 0;
        linefeed(vt);
    }
    vt_cell_t *r = row(vt, vt->y);
    if (vt->insert) {
        break_wide(vt, vt->y, vt->x);
        int n = vt->cols - vt->x - w;
        if (n > 0)
            memmove(&r[vt->x + w], &r[vt->x], sizeof *r * (size_t)n);
        /* 右端からはみ出して半分になった全角の字を消す */
        if (VT_ATTRS(r[vt->cols - 1].ch) & VT_ATTR_WIDE)
            r[vt->cols - 1] = blank(vt);
    }
    break_wide(vt, vt->y, vt->x);
    if (w == 2)
        break_wide(vt, vt->y, vt->x + 1);
    uint32_t attrs = VT_ATTRS(vt->pen.ch);
    r[vt->x].ch = cp | ((attrs | (w == 2 ? VT_ATTR_WIDE : 0)) << 21);
    r[vt->x].fg = vt->pen.fg;
    r[vt->x].bg = vt->pen.bg;
    if (w == 2) {
        r[vt->x + 1].ch = ' ' | ((attrs | VT_ATTR_TAIL) << 21);
        r[vt->x + 1].fg = vt->pen.fg;
        r[vt->x + 1].bg = vt->pen.bg;
    }
    vt->dirty[vt->y] = 1;
    vt->last_cp = cp;
    vt->x += w;
    if (vt->x >= vt->cols) {
        vt->x = vt->cols - 1;
        if (vt->autowrap)
            vt->wrapnext = true;
    }
}

static void tab_forward(vt_t *vt, int n)
{
    while (n-- > 0) {
        int x = vt->x + 1;
        while (x < vt->cols - 1 && !vt->tabs[x])
            x++;
        vt->x = x < vt->cols ? x : vt->cols - 1;
    }
    vt->wrapnext = false;
}

static void tab_backward(vt_t *vt, int n)
{
    while (n-- > 0) {
        int x = vt->x - 1;
        while (x > 0 && !vt->tabs[x])
            x--;
        vt->x = x > 0 ? x : 0;
    }
    vt->wrapnext = false;
}

static void control(vt_t *vt, unsigned char c)
{
    switch (c) {
    case 0x07:  /* BEL：鳴らさない */
        break;
    case 0x08:
        if (vt->x > 0)
            vt->x--;
        vt->wrapnext = false;
        break;
    case 0x09:
        tab_forward(vt, 1);
        break;
    case 0x0A: case 0x0B: case 0x0C:
        linefeed(vt);
        if (vt->lnm)
            vt->x = 0;
        vt->wrapnext = false;
        break;
    case 0x0D:
        vt->x = 0;
        vt->wrapnext = false;
        break;
    case 0x0E:
        vt->gl = 1;
        break;
    case 0x0F:
        vt->gl = 0;
        break;
    default:
        break;
    }
}

/* ---- CSI ---- */

static int param(const vt_t *vt, int i, int def)
{
    if (i >= vt->nparams || vt->params[i] <= 0)
        return def;
    return vt->params[i];
}

static void reply(vt_t *vt, const char *s)
{
    if (vt->reply)
        vt->reply(vt->ctx, s, strlen(s));
}

static uint32_t color_256(const vt_t *vt, int *i, bool *ok)
{
    /* 38;5;n、38;2;r;g;b、38:5:n、38:2::r:g:b、38:2:r:g:b。*i は最後に読んだ番号に進める */
    int j = *i + 1;
    *ok = false;
    if (j >= vt->nparams)
        return 0;
    if (vt->sub[j]) {
        int k = j;
        while (k < vt->nparams && vt->sub[k])
            k++;
        int cnt = k - j;
        *i = k - 1;
        if (vt->params[j] == 5 && cnt >= 2) {
            *ok = true;
            return VT_COLOR_INDEX(vt->params[j + 1]);
        }
        if (vt->params[j] == 2 && cnt >= 4) {
            *ok = true;
            return VT_COLOR_RGB(vt->params[k - 3] & 255, vt->params[k - 2] & 255, vt->params[k - 1] & 255);
        }
        return 0;
    }
    if (vt->params[j] == 5 && j + 1 < vt->nparams) {
        *i = j + 1;
        *ok = true;
        return VT_COLOR_INDEX(vt->params[j + 1]);
    }
    if (vt->params[j] == 2 && j + 3 < vt->nparams) {
        *i = j + 3;
        *ok = true;
        return VT_COLOR_RGB(vt->params[j + 1] & 255, vt->params[j + 2] & 255, vt->params[j + 3] & 255);
    }
    *i = j;
    return 0;
}

static void sgr(vt_t *vt)
{
    if (vt->nparams == 0) {
        vt->pen.ch = 0;
        vt->pen.fg = vt->pen.bg = VT_COLOR_DEFAULT;
        return;
    }
    uint32_t a = VT_ATTRS(vt->pen.ch);
    for (int i = 0; i < vt->nparams; i++) {
        int p = vt->params[i];
        if (vt->sub[i])
            continue;   /* 知らない副の番号（4:3 の波線など）は読み捨てる */
        switch (p) {
        case 0: a = 0; vt->pen.fg = vt->pen.bg = VT_COLOR_DEFAULT; break;
        case 1: a |= VT_ATTR_BOLD; break;
        case 2: a |= VT_ATTR_DIM; break;
        case 3: a |= VT_ATTR_ITALIC; break;
        case 4: a |= VT_ATTR_UNDER; break;
        case 5: case 6: a |= VT_ATTR_BLINK; break;
        case 7: a |= VT_ATTR_INVERSE; break;
        case 8: a |= VT_ATTR_HIDDEN; break;
        case 9: a |= VT_ATTR_STRIKE; break;
        case 21: a |= VT_ATTR_UNDER; break;
        case 22: a &= ~(VT_ATTR_BOLD | VT_ATTR_DIM); break;
        case 23: a &= ~VT_ATTR_ITALIC; break;
        case 24: a &= ~VT_ATTR_UNDER; break;
        case 25: a &= ~VT_ATTR_BLINK; break;
        case 27: a &= ~VT_ATTR_INVERSE; break;
        case 28: a &= ~VT_ATTR_HIDDEN; break;
        case 29: a &= ~VT_ATTR_STRIKE; break;
        case 39: vt->pen.fg = VT_COLOR_DEFAULT; break;
        case 49: vt->pen.bg = VT_COLOR_DEFAULT; break;
        case 38: case 48: case 58: {
            bool ok;
            uint32_t c = color_256(vt, &i, &ok);
            if (ok && p == 38)
                vt->pen.fg = c;
            else if (ok && p == 48)
                vt->pen.bg = c;
            break;
        }
        default:
            if (p >= 30 && p <= 37)
                vt->pen.fg = VT_COLOR_INDEX(p - 30);
            else if (p >= 40 && p <= 47)
                vt->pen.bg = VT_COLOR_INDEX(p - 40);
            else if (p >= 90 && p <= 97)
                vt->pen.fg = VT_COLOR_INDEX(p - 90 + 8);
            else if (p >= 100 && p <= 107)
                vt->pen.bg = VT_COLOR_INDEX(p - 100 + 8);
            break;
        }
    }
    vt->pen.ch = a << 21;
}

static void set_mode(vt_t *vt, bool on)
{
    for (int i = 0; i < vt->nparams; i++) {
        int p = vt->params[i];
        if (vt->priv == '?') {
            switch (p) {
            case 1: vt->app_cursor = on; break;
            case 6: vt->origin = on; move_to(vt, 0, vt->origin ? vt->top : 0); break;
            case 7: vt->autowrap = on; if (!on) vt->wrapnext = false; break;
            case 25: vt->cursor_visible = on; vt->dirty[vt->y] = 1; break;
            case 47: set_alt_screen(vt, on, false, false); break;
            case 1047: set_alt_screen(vt, on, false, !on); break;
            case 1048: if (on) save_cursor(vt); else restore_cursor(vt); break;
            case 1049: set_alt_screen(vt, on, true, on); break;
            default: break;     /* マウス（1000 など）、貼り付けの囲み（2004）などは使わない */
            }
        } else if (vt->priv == 0) {
            if (p == 4)
                vt->insert = on;
            else if (p == 20)
                vt->lnm = on;
        }
    }
}

static void csi_dispatch(vt_t *vt, unsigned char f)
{
    char buf[64];
    if (vt->priv == '>' || vt->priv == '=' || vt->priv == '<') {
        if (f == 'c' && vt->priv == '>')
            reply(vt, "\x1b[>1;10;0c");     /* 2 つ目の DA */
        return;         /* xterm の拡張（キーの変更 > m など）は読み捨てる */
    }
    if (vt->inter) {
        if (vt->inter == '!' && f == 'p') {     /* DECSTR：やわらかいリセット */
            vt->pen.ch = 0;
            vt->pen.fg = vt->pen.bg = VT_COLOR_DEFAULT;
            vt->insert = vt->origin = vt->app_cursor = false;
            vt->autowrap = vt->cursor_visible = true;
            vt->top = 0;
            vt->bot = vt->rows - 1;
        }
        return;         /* カーソルの形（SP q）なども読み捨てる */
    }
    if (vt->priv == '?' && f != 'h' && f != 'l')
        return;         /* DECRQM などは答えない */
    int n = param(vt, 0, 1);
    switch (f) {
    case '@': {
        if (n > vt->cols - vt->x)
            n = vt->cols - vt->x;
        vt_cell_t *r = row(vt, vt->y);
        break_wide(vt, vt->y, vt->x);
        memmove(&r[vt->x + n], &r[vt->x], sizeof *r * (size_t)(vt->cols - vt->x - n));
        clear_cells(vt, vt->y, vt->x, vt->x + n - 1);
        if (VT_ATTRS(r[vt->cols - 1].ch) & VT_ATTR_WIDE)
            r[vt->cols - 1] = blank(vt);
        vt->wrapnext = false;
        break;
    }
    case 'A': case 'F': {
        /* スクロールの範囲の中にいれば、範囲の上端で止まる */
        int y = vt->y - n;
        if (vt->y >= vt->top && y < vt->top)
            y = vt->top;
        vt->y = clampi(y, 0, vt->rows - 1);
        if (f == 'F')
            vt->x = 0;
        vt->wrapnext = false;
        break;
    }
    case 'B': case 'e': case 'E': {
        int y = vt->y + n;
        if (vt->y <= vt->bot && y > vt->bot)
            y = vt->bot;
        vt->y = clampi(y, 0, vt->rows - 1);
        if (f == 'E')
            vt->x = 0;
        vt->wrapnext = false;
        break;
    }
    case 'C': case 'a': vt->x = clampi(vt->x + n, 0, vt->cols - 1); vt->wrapnext = false; break;
    case 'D': vt->x = clampi(vt->x - n, 0, vt->cols - 1); vt->wrapnext = false; break;
    case 'G': case '`': vt->x = clampi(n - 1, 0, vt->cols - 1); vt->wrapnext = false; break;
    case 'H': case 'f':
        move_to(vt, param(vt, 1, 1) - 1, param(vt, 0, 1) - 1 + (vt->origin ? vt->top : 0));
        break;
    case 'I': tab_forward(vt, n); break;
    case 'J': erase_screen(vt, vt->nparams ? vt->params[0] : 0); break;
    case 'K': {
        int m = vt->nparams ? vt->params[0] : 0;
        if (m == 0)
            clear_cells(vt, vt->y, vt->x, vt->cols - 1);
        else if (m == 1)
            clear_cells(vt, vt->y, 0, vt->x);
        else if (m == 2)
            clear_cells(vt, vt->y, 0, vt->cols - 1);
        break;
    }
    case 'L':
        if (vt->y >= vt->top && vt->y <= vt->bot) {
            scroll_down(vt, vt->y, vt->bot, n);
            vt->x = 0;
            vt->wrapnext = false;
        }
        break;
    case 'M':
        if (vt->y >= vt->top && vt->y <= vt->bot) {
            /* 消した行は流れた行に入れない（画面の途中の行なので） */
            scroll_up_keep(vt, vt->y, vt->bot, n, false);
            vt->x = 0;
            vt->wrapnext = false;
        }
        break;
    case 'P': {
        if (n > vt->cols - vt->x)
            n = vt->cols - vt->x;
        vt_cell_t *r = row(vt, vt->y);
        break_wide(vt, vt->y, vt->x);
        if (vt->x + n < vt->cols)
            break_wide(vt, vt->y, vt->x + n);
        memmove(&r[vt->x], &r[vt->x + n], sizeof *r * (size_t)(vt->cols - vt->x - n));
        clear_cells(vt, vt->y, vt->cols - n, vt->cols - 1);
        vt->wrapnext = false;
        break;
    }
    case 'S': scroll_up(vt, vt->top, vt->bot, n); break;
    case 'T': scroll_down(vt, vt->top, vt->bot, n); break;
    case 'X': clear_cells(vt, vt->y, vt->x, vt->x + n - 1); break;
    case 'Z': tab_backward(vt, n); break;
    case 'b':
        if (vt->last_cp)
            for (int i = 0; i < n && i < 4096; i++)
                put_char(vt, vt->last_cp);
        break;
    case 'c':
        if (vt->nparams == 0 || vt->params[0] == 0)
            reply(vt, "\x1b[?62;22c");
        break;
    case 'd': move_to(vt, vt->x, n - 1 + (vt->origin ? vt->top : 0)); break;
    case 'g':
        if (vt->nparams == 0 || vt->params[0] == 0)
            vt->tabs[vt->x] = 0;
        else if (vt->params[0] == 3)
            memset(vt->tabs, 0, (size_t)vt->cols);
        break;
    case 'h': set_mode(vt, true); break;
    case 'l': set_mode(vt, false); break;
    case 'm': sgr(vt); break;
    case 'n':
        if (vt->nparams && vt->params[0] == 5) {
            reply(vt, "\x1b[0n");
        } else if (vt->nparams && vt->params[0] == 6) {
            snprintf(buf, sizeof buf, "\x1b[%d;%dR", vt->y + 1 - (vt->origin ? vt->top : 0), vt->x + 1);
            reply(vt, buf);
        }
        break;
    case 'r': {
        int top = param(vt, 0, 1) - 1;
        int bot = param(vt, 1, vt->rows) - 1;
        if (bot > vt->rows - 1)
            bot = vt->rows - 1;
        if (top < bot) {
            vt->top = top;
            vt->bot = bot;
            move_to(vt, 0, vt->origin ? vt->top : 0);
        }
        break;
    }
    case 's': save_cursor(vt); break;
    case 'u': restore_cursor(vt); break;
    default: break;     /* t（窓の操作）なども読み捨てる */
    }
}

/* ---- ESC ---- */

static void esc_dispatch(vt_t *vt, unsigned char c)
{
    if (vt->inter == '(' || vt->inter == ')') {
        vt->g[vt->inter == ')'] = c == '0' ? CS_GRAPHICS : CS_ASCII;
        return;
    }
    if (vt->inter == '#') {
        if (c == '8') {     /* DECALN：画面を E で埋める */
            for (int y = 0; y < vt->rows; y++) {
                vt_cell_t *r = row(vt, y);
                for (int x = 0; x < vt->cols; x++) {
                    r[x].ch = 'E';
                    r[x].fg = r[x].bg = VT_COLOR_DEFAULT;
                }
            }
            mark(vt, 0, vt->rows - 1);
        }
        return;
    }
    if (vt->inter)
        return;
    switch (c) {
    case '7': save_cursor(vt); break;
    case '8': restore_cursor(vt); break;
    case 'D': linefeed(vt); vt->wrapnext = false; break;
    case 'E': vt->x = 0; linefeed(vt); vt->wrapnext = false; break;
    case 'M': reverse_index(vt); vt->wrapnext = false; break;
    case 'H': vt->tabs[vt->x] = 1; break;
    case 'c': reset(vt); break;
    default: break;     /* = > （テンキーのモード）など */
    }
}

static void osc_dispatch(vt_t *vt)
{
    vt->osc[vt->osc_len] = '\0';
    /* 0 と 2：窓の題 */
    if ((vt->osc[0] == '0' || vt->osc[0] == '2') && vt->osc[1] == ';') {
        snprintf(vt->title, sizeof vt->title, "%s", vt->osc + 2);
    }
}

/* ---- 解読 ---- */

static void begin_seq(vt_t *vt)
{
    vt->nparams = 0;
    vt->have_digit = false;
    vt->priv = 0;
    vt->inter = 0;
    memset(vt->params, 0, sizeof vt->params);
    memset(vt->sub, 0, sizeof vt->sub);
}

static void feed(vt_t *vt, unsigned char c)
{
    /* どの状態でも効くもの */
    if (c == 0x18 || c == 0x1A) {   /* CAN、SUB：途中の指示を捨てる */
        vt->state = DS_GROUND;
        return;
    }
    if (c == 0x1B && vt->state != DS_OSC && vt->state != DS_STRING) {
        vt->state = DS_ESC;
        begin_seq(vt);
        return;
    }

    switch (vt->state) {
    case DS_GROUND:
        if (c < 0x20 || c == 0x7F) {
            if (c != 0x7F)
                control(vt, c);
        } else {
            put_char(vt, c);
        }
        break;

    case DS_ESC:
        if (c < 0x20) {
            control(vt, c);
        } else if (c == '[') {
            vt->state = DS_CSI;
        } else if (c == ']') {
            vt->state = DS_OSC;
            vt->osc_len = 0;
            vt->string_esc = false;
        } else if (c == 'P' || c == 'X' || c == '^' || c == '_') {
            vt->state = DS_STRING;      /* DCS、SOS、PM、APC：読み捨てる */
            vt->string_esc = false;
        } else if (c >= 0x20 && c <= 0x2F) {
            vt->inter = (char)c;
            vt->state = DS_ESC_INTER;
        } else {
            esc_dispatch(vt, c);
            vt->state = DS_GROUND;
        }
        break;

    case DS_ESC_INTER:
        if (c < 0x20)
            control(vt, c);
        else if (c >= 0x30 && c <= 0x7E) {
            esc_dispatch(vt, c);
            vt->state = DS_GROUND;
        }
        break;

    case DS_CSI:
        if (c < 0x20) {
            control(vt, c);
        } else if (c >= '0' && c <= '9') {
            if (vt->nparams == 0)
                vt->nparams = 1;
            int *p = &vt->params[vt->nparams - 1];
            if (*p < 100000)
                *p = *p * 10 + (c - '0');
            vt->have_digit = true;
        } else if (c == ';' || c == ':') {
            if (vt->nparams == 0)
                vt->nparams = 1;
            if (vt->nparams < MAX_PARAMS) {
                vt->sub[vt->nparams] = c == ':';
                vt->params[vt->nparams++] = 0;
            }
        } else if (c >= 0x3C && c <= 0x3F) {
            if (vt->nparams == 0)
                vt->priv = (char)c;
        } else if (c >= 0x20 && c <= 0x2F) {
            vt->inter = (char)c;
        } else if (c >= 0x40 && c <= 0x7E) {
            csi_dispatch(vt, c);
            vt->state = DS_GROUND;
        }
        break;

    case DS_OSC:
        if (vt->string_esc) {
            vt->string_esc = false;
            if (c == '\\') {
                osc_dispatch(vt);
                vt->state = DS_GROUND;
                break;
            }
            /* ESC のあとが \ でない：OSC を捨てて、ESC から読み直す */
            vt->state = DS_ESC;
            begin_seq(vt);
            feed(vt, c);
            break;
        }
        if (c == 0x07) {
            osc_dispatch(vt);
            vt->state = DS_GROUND;
        } else if (c == 0x1B) {
            vt->string_esc = true;
        } else if (vt->osc_len < OSC_MAX - 1) {
            vt->osc[vt->osc_len++] = (char)c;
        }
        break;

    case DS_STRING:
        if (vt->string_esc) {
            vt->string_esc = false;
            if (c == '\\') {
                vt->state = DS_GROUND;
                break;
            }
        }
        if (c == 0x1B)
            vt->string_esc = true;
        else if (c == 0x07)
            vt->state = DS_GROUND;
        break;
    }
}

void vt_write(vt_t *vt, const char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];
        /* UTF-8 は、字を書く状態のときだけ組み立てる（指示の中は ASCII だけ） */
        if (vt->utf_need > 0) {
            if ((c & 0xC0) == 0x80) {
                vt->utf_cp = (vt->utf_cp << 6) | (c & 0x3F);
                if (--vt->utf_need == 0) {
                    uint32_t cp = vt->utf_cp;
                    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                        cp = 0xFFFD;
                    if (vt->state == DS_GROUND)
                        put_char(vt, cp);
                }
                continue;
            }
            vt->utf_need = 0;
            if (vt->state == DS_GROUND)
                put_char(vt, 0xFFFD);
        }
        if (c >= 0x80 && (vt->state == DS_GROUND || vt->state == DS_OSC)) {
            if (vt->state == DS_OSC) {      /* 窓の題の日本語はそのまま */
                if (vt->osc_len < OSC_MAX - 1)
                    vt->osc[vt->osc_len++] = (char)c;
                continue;
            }
            if ((c & 0xE0) == 0xC0) {
                vt->utf_cp = c & 0x1F;
                vt->utf_need = 1;
            } else if ((c & 0xF0) == 0xE0) {
                vt->utf_cp = c & 0x0F;
                vt->utf_need = 2;
            } else if ((c & 0xF8) == 0xF0) {
                vt->utf_cp = c & 0x07;
                vt->utf_need = 3;
            } else {
                put_char(vt, 0xFFFD);
            }
            continue;
        }
        feed(vt, c);
    }
}

/* ---- 読む ---- */

int vt_cols(const vt_t *vt)
{
    return vt->cols;
}

int vt_rows(const vt_t *vt)
{
    return vt->rows;
}

const vt_cell_t *vt_line(const vt_t *vt, int y)
{
    if (y >= 0)
        return y < vt->rows ? vt->line[vt->screen][y] : NULL;
    if (vt->screen != 0 || -y > vt->sb_count)
        return NULL;
    int i = (vt->sb_next + y + vt->sb_max) % vt->sb_max;
    return vt->sb + (size_t)i * vt->cols;
}

int vt_scrollback_count(const vt_t *vt)
{
    return vt->screen == 0 ? vt->sb_count : 0;
}

unsigned long vt_scrolled_total(const vt_t *vt)
{
    return vt->scrolled;
}

void vt_cursor(const vt_t *vt, int *x, int *y, bool *visible)
{
    *x = vt->x;
    *y = vt->y;
    *visible = vt->cursor_visible;
}

bool vt_alt_screen(const vt_t *vt)
{
    return vt->screen == 1;
}

const char *vt_title(const vt_t *vt)
{
    return vt->title;
}

bool vt_dirty(const vt_t *vt, int y)
{
    return y >= 0 && y < vt->rows && vt->dirty[y];
}

void vt_clear_dirty(vt_t *vt)
{
    memset(vt->dirty, 0, (size_t)vt->rows);
}

/* ---- キー ---- */

static size_t put_utf8(uint32_t cp, char *out)
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* Ctrl ＋ 字 → 制御文字。対応がなければ −1 */
static int ctrl_char(uint32_t c)
{
    if (c >= 'a' && c <= 'z')
        return (int)(c - 'a' + 1);
    if (c >= 'A' && c <= 'Z')
        return (int)(c - 'A' + 1);
    switch (c) {
    case '@': case ' ': case '2': return 0;
    case '[': case '3': return 0x1B;
    case '\\': case '4': return 0x1C;
    case ']': case '5': return 0x1D;
    case '^': case '6': case '`': case '~': return 0x1E;
    case '_': case '-': case '/': case '7': return 0x1F;
    case '8': case '?': return 0x7F;
    default: return -1;
    }
}

size_t vt_encode_key(const vt_t *vt, uint32_t key, int mods, char *out)
{
    size_t n = 0;
    int m = 1 + ((mods & VT_MOD_SHIFT) ? 1 : 0) + ((mods & VT_MOD_ALT) ? 2 : 0) + ((mods & VT_MOD_CTRL) ? 4 : 0);

    if (key < VT_KEY_ENTER) {
        if (mods & VT_MOD_ALT)
            out[n++] = 0x1B;
        if (mods & VT_MOD_CTRL) {
            int c = ctrl_char(key);
            if (c < 0)
                return 0;
            out[n++] = (char)c;
            return n;
        }
        return n + put_utf8(key, out + n);
    }

    /* カーソルのキーと Home・End：修飾なしなら ESC [ A（アプリのモードでは ESC O A）、あれば ESC [ 1 ; m A */
    char letter = 0;
    switch (key) {
    case VT_KEY_UP: letter = 'A'; break;
    case VT_KEY_DOWN: letter = 'B'; break;
    case VT_KEY_RIGHT: letter = 'C'; break;
    case VT_KEY_LEFT: letter = 'D'; break;
    case VT_KEY_HOME: letter = 'H'; break;
    case VT_KEY_END: letter = 'F'; break;
    case VT_KEY_F1: letter = 'P'; break;
    case VT_KEY_F1 + 1: letter = 'Q'; break;
    case VT_KEY_F1 + 2: letter = 'R'; break;
    case VT_KEY_F1 + 3: letter = 'S'; break;
    default: break;
    }
    if (letter) {
        bool fkey = key >= VT_KEY_F1;
        if (m > 1)
            return (size_t)snprintf(out, 16, "\x1b[1;%d%c", m, letter);
        return (size_t)snprintf(out, 16, "\x1b%c%c", (fkey || vt->app_cursor) ? 'O' : '[', letter);
    }

    int tilde = 0;
    switch (key) {
    case VT_KEY_INSERT: tilde = 2; break;
    case VT_KEY_DELETE: tilde = 3; break;
    case VT_KEY_PGUP: tilde = 5; break;
    case VT_KEY_PGDN: tilde = 6; break;
    default:
        if (key >= VT_KEY_F1 + 4 && key <= VT_KEY_F1 + 11) {
            static const int codes[] = { 15, 17, 18, 19, 20, 21, 23, 24 };
            tilde = codes[key - VT_KEY_F1 - 4];
        }
        break;
    }
    if (tilde) {
        if (m > 1)
            return (size_t)snprintf(out, 16, "\x1b[%d;%d~", tilde, m);
        return (size_t)snprintf(out, 16, "\x1b[%d~", tilde);
    }

    if (mods & VT_MOD_ALT)
        out[n++] = 0x1B;
    switch (key) {
    case VT_KEY_ENTER: out[n++] = '\r'; break;
    case VT_KEY_BACKSPACE: out[n++] = (mods & VT_MOD_CTRL) ? 0x08 : 0x7F; break;
    case VT_KEY_ESC: out[n++] = 0x1B; break;
    case VT_KEY_TAB:
        if (mods & VT_MOD_SHIFT)
            return (size_t)snprintf(out, 16, "\x1b[Z");
        out[n++] = '\t';
        break;
    default: return 0;
    }
    return n;
}
