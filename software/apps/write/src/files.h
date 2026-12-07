/*
 * ファイルの小物（OS ごとの違いをここに集める）。パスは UTF-8。LVGL を使わない。
 * Windows では、日本語のファイル名が化けないよう、ワイド文字の API を使う。
 */
#ifndef SKJAR_WRITE_FILES_H
#define SKJAR_WRITE_FILES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define FILE_NAME_MAX 200
#define FILE_SEP_CHAR (file_sep()[0])

typedef struct {
    char name[FILE_NAME_MAX];
    long long mtime;        /* 新しいほど大きい */
    long long size;
} file_entry_t;

const char *file_sep(void);     /* "/" か "\\" */
FILE *file_open(const char *path, const char *mode);
bool file_exists(const char *path);
/* 丸ごと読む（max バイトまで）。*data は malloc したもので、'\0' で終わる */
bool file_read_all(const char *path, char **data, size_t *len, size_t max);
/* 一時ファイルに書いてから、名前を付け替える（書いている途中で止まっても、元のファイルが残る） */
bool file_write_all(const char *path, const char *data, size_t len);
/* フォルダを作る（親も。もうあればそのまま） */
bool file_make_dirs(const char *dir);
/* dir の .md と .txt を、新しい順に out に入れる。入れた数を返す（開けなければ −1） */
int file_list_documents(const char *dir, file_entry_t *out, int max);
/* ホームのフォルダ（わからなければ "."） */
const char *file_home(void);

#endif /* SKJAR_WRITE_FILES_H */
