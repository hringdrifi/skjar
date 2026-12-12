/* editor.c（キーと操作）と layout.c（行の折り返しと描画）が共有する状態。ほかからは使わない */
#ifndef SKJAR_WRITE_EDITOR_PRIV_H
#define SKJAR_WRITE_EDITOR_PRIV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#include "files.h"
#include "kkc.h"
#include "romaji.h"
#include "text.h"

#define SCREEN_W        1920
#define SCREEN_H        480
#define SIDE_W          300     /* 左の柱（ファイル名、状態、ボタン） */
#define VIEW_W          (SCREEN_W - SIDE_W)
#define PAD_X           48      /* 文章の左右の余白 */
#define PAD_Y           14
#define BAR_H           50      /* 下の入力欄（検索、名前を付けて保存、確認） */
#define COMPOSE_MAX     1024    /* 入力中の文字（未確定）のバイト数の上限 */
#define FILES_MAX       64
#define ROW_H           44      /* ファイルの一覧の 1 行 */

#define COLOR_BG        lv_color_hex(0x16181C)
#define COLOR_PANEL     lv_color_hex(0x1F2227)
#define COLOR_TEXT      lv_color_hex(0xE8E6E3)
#define COLOR_HEAD      lv_color_hex(0xFFFFFF)
#define COLOR_DIM       lv_color_hex(0x6B7078)
#define COLOR_ACCENT    lv_palette_main(LV_PALETTE_ORANGE)
#define COLOR_CODE      lv_color_hex(0xE6B673)
#define COLOR_CODE_BG   lv_color_hex(0x23272E)
#define COLOR_QUOTE     lv_color_hex(0xA9B4C0)
#define COLOR_LINK      lv_color_hex(0x6CB6FF)
#define COLOR_ITALIC    lv_color_hex(0xC3E88D)
#define COLOR_SELECT    lv_color_hex(0x2F4A6B)
#define COLOR_BUTTON    lv_palette_darken(LV_PALETTE_GREY, 3)
#define COLOR_ERROR     lv_color_hex(0xFF5252)

enum { F_BODY = 0, F_H3, F_H2, F_H1, F_UI, F_COUNT };

typedef enum { IME_NONE = 0, IME_PRE, IME_CONV } ime_state_t;
typedef enum { MODE_EDIT = 0, MODE_PROMPT, MODE_OPEN, MODE_CONFIRM } editor_mode_t;
typedef enum { PROMPT_FIND = 0, PROMPT_SAVE_AS } prompt_kind_t;
typedef enum { ACT_NONE = 0, ACT_QUIT, ACT_NEW, ACT_OPEN, ACT_OVERWRITE } pending_t;

/* 画面の 1 行（折り返したあとの行）。位置は、表示用のバッファ（disp）のバイトの位置 */
typedef struct {
    uint32_t start;
    uint32_t end;           /* 改行は含まない */
    int32_t y;              /* 文書の頭からの位置 */
    int32_t h;
    int16_t x;              /* 行の頭の字の位置（折り返した行は、記号の幅だけ下げる） */
    uint8_t kind;           /* md_kind_t */
    uint8_t font;
    uint8_t first;          /* 段落の最初の行 */
    uint16_t marker_len;    /* 最初の行の、頭の記号のバイト数 */
} vline_t;

typedef struct {
    /* 文書 */
    text_t doc;
    size_t cursor;
    size_t anchor;          /* 選択の始まり（選んでいなければ cursor と同じ） */
    bool bias_left;         /* カーソルが折り返しの境目にあるとき、前の行の終わりに出す */
    int want_x;             /* ↑ ↓ で保つ横の位置（−1 なら、いまの位置から決める） */
    char path[1024];        /* 空なら、まだ名前がない */
    char docs_dir[900];

    /* 日本語の入力 */
    bool ime_on;
    bool preview;
    ime_state_t ime;
    romaji_t roma;
    char pre[KKC_READING_MAX];
    kkc_t kkc;
    dict_t *dict;
    bool cand_shown;        /* 候補の一覧を出している（変換開始時から） */

    /* 画面の状態 */
    editor_mode_t mode;
    prompt_kind_t prompt_kind;
    char prompt[256];
    pending_t pending;      /* 確認のあとにすること */
    int pending_file;
    char pending_path[1024];
    file_entry_t files[FILES_MAX];
    int file_count;
    int file_sel;
    char message[160];
    bool message_error;
    uint32_t message_ms;
    char *clip;
    size_t clip_len;

    /* 表示（layout.c） */
    const lv_font_t *font[F_COUNT];
    int line_h[F_COUNT];
    lv_obj_t *canvas;
    char *disp;             /* 文書に、入力中の文字を差し込んだもの */
    uint8_t *style;         /* disp の 1 バイトごとの飾り（markdown.h） */
    size_t disp_len;
    size_t disp_cap;
    size_t comp_at;         /* 入力中の文字の、disp の中の位置と長さ */
    size_t comp_len;
    size_t focus_at;        /* 変換中：選んでいる文節の位置と長さ（disp の中） */
    size_t focus_len;
    vline_t *lines;
    int line_count;
    int line_cap;
    int32_t scroll_y;
    int32_t content_h;
    bool blink_on;
} editor_state_t;

extern editor_state_t E;

/* layout.c */
/* font_path が NULL なら、決まった場所から日本語のフォントを探す。body_px は本文の字の大きさ */
void layout_init(lv_obj_t *parent, const char *font_path, int body_px);
/* 入力中の文字（composing。なければ長さ 0）を差し込んで、行を折り返し直す。描き直しも頼む。
 * focus_off / focus_len は、変換中に選んでいる文節（composing の中の位置。なければ長さ 0）。
 * 入力欄が出ている間（MODE_EDIT でない）は、入力中の文字は入力欄に出す */
void layout_update(const char *composing, size_t composing_len, size_t focus_off, size_t focus_len);
int layout_view_h(void);                        /* 文章の見える高さ */
int layout_line_of(size_t disp_pos, bool bias_left);
int layout_x_of(int line, size_t disp_pos);     /* canvas の中の横の位置 */
size_t layout_pos_at(int line, int x);          /* 横の位置に一番近い字の境目（disp の位置） */
int layout_line_at_y(int y);                    /* 文書の頭からの縦の位置 → 行 */
void layout_show_cursor(void);                  /* カーソルが見えるように送る */
void layout_scroll_by(int dy);
size_t layout_cursor_disp(void);                /* カーソルの、disp の中の位置 */
size_t layout_disp_to_doc(size_t disp_pos);
int layout_text_width(int font, const char *s, size_t len);

/* editor.c（layout.c のタッチの処理から呼ぶ） */
void editor_tap_text(size_t doc_pos, bool bias_left);
void editor_toggle_task(size_t pos);
void editor_tap_file(int index);

#endif /* SKJAR_WRITE_EDITOR_PRIV_H */
