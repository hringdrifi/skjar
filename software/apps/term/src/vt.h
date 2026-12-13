/*
 * 端末の画面（VT100 / xterm の一部）。子のシェルが書いたバイト列を読んで、文字のセルの表にする。
 * LVGL にも OS にもよらない（テストで、そのまま動かす）。描くのは term_view.c、子を動かすのは pty.c。
 *
 * TERM=xterm-256color として動く範囲：カーソルの移動、消去、行と字の挿入・削除、スクロールの範囲、
 * 色（16 色、256 色、24 ビット）と太字・下線・反転など、もう 1 つの画面（vim や less の全画面）、
 * DEC の罫線の字、UTF-8 と全角の字（2 セル）。マウス、字の大きさを変える指示などは読み捨てる。
 */
#ifndef SKJAR_VT_H
#define SKJAR_VT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* セルの ch：下の 21 ビットが文字（Unicode）、上の 11 ビットが飾り（VT_ATTR_...） */
#define VT_CP(ch)        ((ch) & 0x1FFFFFu)
#define VT_ATTRS(ch)     ((ch) >> 21)
#define VT_ATTR_BOLD     0x001u
#define VT_ATTR_DIM      0x002u
#define VT_ATTR_ITALIC   0x004u
#define VT_ATTR_UNDER    0x008u
#define VT_ATTR_BLINK    0x010u
#define VT_ATTR_INVERSE  0x020u
#define VT_ATTR_HIDDEN   0x040u
#define VT_ATTR_STRIKE   0x080u
#define VT_ATTR_WIDE     0x100u     /* 全角の字の左半分（右のセルは VT_ATTR_TAIL） */
#define VT_ATTR_TAIL     0x200u     /* 全角の字の右半分。描かない */

/* 色：上の 8 ビットが種類 */
#define VT_COLOR_DEFAULT 0x00000000u                /* 既定の字・地の色 */
#define VT_COLOR_INDEX(i) (0x01000000u | (uint8_t)(i))  /* 256 色の番号 */
#define VT_COLOR_RGB(r, g, b) (0x02000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define VT_COLOR_KIND(c) ((c) >> 24)

typedef struct {
    uint32_t ch;
    uint32_t fg, bg;
} vt_cell_t;

/* 子に返す答え（カーソルの位置を聞かれたときなど） */
typedef void (*vt_reply_fn)(void *ctx, const char *data, size_t len);

typedef struct vt vt_t;

/* scrollback：画面の上に流れた行をいくつまで残すか */
vt_t *vt_new(int cols, int rows, int scrollback, vt_reply_fn reply, void *ctx);
void vt_free(vt_t *vt);

void vt_write(vt_t *vt, const char *data, size_t len);

int vt_cols(const vt_t *vt);
int vt_rows(const vt_t *vt);
/* 行を読む。0〜rows−1 が画面、−1 が画面のすぐ上に流れた行、−vt_scrollback_count が最も古い行 */
const vt_cell_t *vt_line(const vt_t *vt, int y);
int vt_scrollback_count(const vt_t *vt);
/* 画面から流れ出た行の数の合計（流れた分だけ、遡って見ている位置をずらすため） */
unsigned long vt_scrolled_total(const vt_t *vt);

void vt_cursor(const vt_t *vt, int *x, int *y, bool *visible);
/* もう 1 つの画面（全画面のアプリ）を出しているか */
bool vt_alt_screen(const vt_t *vt);
const char *vt_title(const vt_t *vt);

/* 描き直す行（書き換わった行）。vt_clear_dirty で消す */
bool vt_dirty(const vt_t *vt, int y);
void vt_clear_dirty(vt_t *vt);

/* 字の幅（セルの数）：全角は 2、結合文字などは 0、ほかは 1 */
int vt_wcwidth(uint32_t cp);

/* ---- キーを子に送るバイト列にする ---- */

enum {
    VT_KEY_ENTER = 0x110000,        /* Unicode の外の番号 */
    VT_KEY_BACKSPACE, VT_KEY_TAB, VT_KEY_ESC,
    VT_KEY_UP, VT_KEY_DOWN, VT_KEY_RIGHT, VT_KEY_LEFT,
    VT_KEY_HOME, VT_KEY_END, VT_KEY_PGUP, VT_KEY_PGDN, VT_KEY_INSERT, VT_KEY_DELETE,
    VT_KEY_F1, /* … VT_KEY_F1 + 11 = F12 */
};
#define VT_MOD_SHIFT 1
#define VT_MOD_ALT   2
#define VT_MOD_CTRL  4

/* key は文字（Unicode）か VT_KEY_...。out には 16 バイトあればよい。書いたバイト数を返す（送らないキーは 0） */
size_t vt_encode_key(const vt_t *vt, uint32_t key, int mods, char *out);

#endif /* SKJAR_VT_H */
