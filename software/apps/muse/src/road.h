/*
 * 「一筆の道」の中身（skjar-muse 用）。依頼 1 つと、それへの答えを 1 つの点として、古い順に覚える。
 * 点の見出しは、AI に作らせず、記録から決まったルールで作る（road_heading）。
 * LVGL を使わないので、画面なしで試せる（tests/road_test.c）。
 */
#ifndef SKJAR_MUSE_ROAD_H
#define SKJAR_MUSE_ROAD_H

#include <stdbool.h>
#include <stddef.h>

#define ROAD_POINTS_MAX 200     /* 超えたら古い点から忘れる */
#define ROAD_MARKS_MAX  8       /* 線の上に出す、コマンドと編集の印の数 */
#define ROAD_NAME_MAX   160

typedef enum { ROAD_WORKING, ROAD_DONE, ROAD_STOPPED, ROAD_FAILED } road_state_t;

typedef struct {
    char *request;              /* 送った依頼 */
    bool spoken;                /* 声で頼んだ。文字が届いたら、request を入れ替える */
    char *answer;               /* 答えの全文（届いた分まで） */
    size_t answer_len, answer_cap;
    size_t last_block;          /* 最後のひとまとまりの始まり（途中経過の文を見出しにしないため） */
    bool block_open;
    road_state_t state;
    int files;                  /* 変えたファイルの数 */
    char file[ROAD_NAME_MAX];   /* 最後に変えたファイル（フォルダは除く） */
    int added, removed;         /* 変えた行数の合計 */
    int commands;               /* 動かしたコマンドの数 */
    char command[ROAD_NAME_MAX];
    bool command_ok;
    int marks;                  /* 線の上の印（コマンドと編集を合わせて、古い順） */
    bool mark_ok[ROAD_MARKS_MAX];
} road_point_t;

void road_clear(void);
int road_count(void);
road_point_t *road_at(int index);
road_point_t *road_last(void);          /* なければ NULL */

/* 届いた順に呼ぶ。最後の点に足す */
bool road_begin(const char *request);
/* 過去の会話を、いちばん古い点の前に足す。answer の中の 0x1E は、文のまとまりの区切り。いっぱいなら false */
bool road_insert(const char *request, const char *answer, bool spoken);
void road_spoken(void);                 /* 最後の点は、声で頼んだもの */
void road_request(const char *request); /* 最後に声で頼んだ点の依頼を入れ替える。なければ何もしない */
void road_text(const char *delta);
void road_text_clear(void);             /* 答えの文を消す（あとから直されたとき、送り直す前に） */
void road_text_end(void);               /* ひとまとまりの文が終わった */
void road_edit(const char *path, int added, int removed, bool ok);
void road_command(const char *command, bool ok);
void road_end(road_state_t state);

/* 点の 2 行目の見出し。上から順に、当てはまるものを使う：
 *   失敗・中断 → ファイルの変更 → コマンドの結果 → 答えの最初の文 */
void road_heading(const road_point_t *p, char *out, size_t size);

/* 最初の文を取り出す（前置き、Markdown の記号、コードを飛ばす）。なければ空 */
void road_first_sentence(const char *text, char *out, size_t size);

#endif /* SKJAR_MUSE_ROAD_H */
