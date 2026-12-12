/*
 * Markdown の見た目を決めるための解析（行の種類と、行の中の飾り）。LVGL を使わない。
 *
 * 文書は書き換えない。画面で「それらしく」見せるための情報を返すだけで、記号（#、**、- など）は
 * 文書に残り、画面でも薄い色で見える。対応するのは、よく使うものだけ：
 *   行：見出し（# ## ###。#### 以上は ### と同じ）、箇条書き（- * +）、番号つき（1. 1)）、引用（>）、
 *       罫線（--- *** ___）、コードの囲み（``` か ~~~ の行と、その間の行）
 *   行の中：**太字** __太字__、*斜体* _斜体_、`コード`、~~打ち消し~~、[リンク](URL)
 */
#ifndef SKJAR_WRITE_MARKDOWN_H
#define SKJAR_WRITE_MARKDOWN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MD_PARA = 0,
    MD_H1,
    MD_H2,
    MD_H3,
    MD_BULLET,
    MD_NUMBER,
    MD_QUOTE,
    MD_RULE,
    MD_FENCE,       /* ``` の行 */
    MD_CODE,        /* ``` の間の行 */
    MD_TABLE_HEAD, MD_TABLE_ROW,
} md_kind_t;

typedef struct {
    md_kind_t kind;
    int indent;         /* 行の頭の空白のバイト数 */
    int marker_len;     /* 行の頭の空白と記号（と、その次の空白 1 つ）のバイト数。なければ 0 */
} md_line_t;

/* 行（改行を含まない）の種類。in_code は、コードの囲みの中にいるか */
md_line_t md_classify(const char *line, size_t len, bool in_code);

/* 行の中の飾り（1 バイトごとのビット） */
#define MD_BOLD     0x01
#define MD_ITALIC   0x02
#define MD_CODESPAN 0x04
#define MD_STRIKE   0x08
#define MD_LINK     0x10
#define MD_MARK     0x20    /* 記号そのもの（薄く描く） */

/* s の from バイト目から後ろの飾りを style（len バイト）に入れる。from より前は 0 にする */
void md_inline(const char *s, size_t len, size_t from, uint8_t *style);

#define MD_COLS 8
typedef struct { size_t start, end; } md_cell_t;
int md_cells(const char *s, size_t n, md_cell_t cells[MD_COLS], bool separator);
/* チェック欄の空白か x の位置。該当しなければ 0 */
size_t md_task(const char *s, size_t n);

#endif /* SKJAR_WRITE_MARKDOWN_H */
