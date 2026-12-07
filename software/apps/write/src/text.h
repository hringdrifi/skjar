/*
 * 文書の中身（UTF-8 の 1 本のバッファ）と、元に戻す・やり直す。LVGL を使わない。
 *
 * 位置はバイトの位置で、いつも文字の境目にある。改行は LF だけ（読むときに CR を落とす）。
 * 変更は text_replace の 1 つだけで、元に戻すための記録もそこで取る。続けて打った文字は 1 つの記録に
 * まとめる（text_break_undo で区切る）。
 */
#ifndef SKJAR_WRITE_TEXT_H
#define SKJAR_WRITE_TEXT_H

#include <stdbool.h>
#include <stddef.h>

#define TEXT_UNDO_MAX 400

typedef struct {
    size_t pos;
    char *del;              /* 消した文字 */
    size_t del_len;
    char *ins;              /* 入れた文字 */
    size_t ins_len;
    size_t cursor_before;
    size_t cursor_after;
    unsigned id_before;     /* この変更の前と後の「文書の状態の番号」（保存してあるかを見る） */
    unsigned id_after;
} text_edit_t;

typedef struct {
    char *data;             /* いつも '\0' で終わる */
    size_t len;
    size_t cap;
    text_edit_t undo[TEXT_UNDO_MAX];
    int undo_count;         /* 記録の数 */
    int undo_pos;           /* 次に元に戻すのは undo[undo_pos - 1]。やり直すのは undo[undo_pos] */
    bool merge;             /* 次の「文字を入れるだけ」の変更を、前の記録につなげてよい */
    unsigned state_id;      /* いまの状態の番号 */
    unsigned next_id;
    unsigned saved_id;      /* 保存したときの状態の番号 */
} text_t;

void text_init(text_t *t);
void text_free(text_t *t);

/* 中身を入れ替える（ファイルを読んだとき）。CR を落とし、記録を消し、「保存してある」にする */
bool text_set(text_t *t, const char *data, size_t len);

/* pos から del_len バイトを消して、ins を入れる。cursor_before / cursor_after は、元に戻す・やり直すで
 * カーソルを置く位置 */
bool text_replace(text_t *t, size_t pos, size_t del_len, const char *ins, size_t ins_len,
                  size_t cursor_before, size_t cursor_after);
/* 次の変更を、前の記録につなげない */
void text_break_undo(text_t *t);
/* 元に戻した・やり直したら true で、cursor にカーソルの位置を入れる */
bool text_undo(text_t *t, size_t *cursor);
bool text_redo(text_t *t, size_t *cursor);

bool text_modified(const text_t *t);
void text_mark_saved(text_t *t);

/* 文字の境目を 1 つ進む・戻る */
size_t text_next(const text_t *t, size_t pos);
size_t text_prev(const text_t *t, size_t pos);
/* pos のある行の頭と、行の終わり（改行の位置か、文書の終わり） */
size_t text_line_start(const text_t *t, size_t pos);
size_t text_line_end(const text_t *t, size_t pos);
/* 文字の数（改行は数えない） */
size_t text_count_chars(const text_t *t);

/* UTF-8 の小物：s の 1 文字を読んで、そのバイト数を返す（壊れたバイトは 1 バイトの U+FFFD） */
int utf8_decode(const char *s, size_t len, unsigned *cp);
int utf8_encode(unsigned cp, char *out);

#endif /* SKJAR_WRITE_TEXT_H */
