/*
 * 録音のファイル（クリップ）の置き場所と一覧。LVGL を使わない（テストする）。
 *
 * 置き場所は、ホームの Recordings（Linux：~/Recordings、Windows：%USERPROFILE%\Recordings。--dir で変えられる）。
 * ファイルの名前は録音を始めた時刻：rec-YYYYMMDD-HHMMSS.wav（同じ秒にもう 1 つあれば -2、-3 … を付ける）。
 */
#ifndef SKJAR_CLIPS_H
#define SKJAR_CLIPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define CLIPS_MAX       500
#define CLIPS_NAME_MAX  96

typedef struct {
    char name[CLIPS_NAME_MAX];  /* フォルダの中の名前（.wav まで） */
    int64_t mtime;              /* 変えた時刻（秒）。一覧は新しい順 */
    long duration_ms;           /* 長さ。読めなければ −1 */
} clip_t;

/* 既定の置き場所（ホームの Recordings） */
const char *clips_default_dir(void);
/* なければ作る（親は作らない）。あれば・作れたら true */
bool clips_make_dir(const char *dir);
/* dir の .wav を新しい順に out へ（最大 max）。数を返す（フォルダが開けなければ 0） */
int clips_list(const char *dir, clip_t *out, int max);
/* dir と name をつなぐ */
void clips_path(const char *dir, const char *name, char *out, size_t size);
/* 時刻 t に始めた録音の、まだない名前を out へ。作れたら true */
bool clips_new_name(const char *dir, time_t t, char *out, size_t size);
/* 消せたら true */
bool clips_delete(const char *dir, const char *name);

/* 一覧に出す題：rec-20261209-140322.wav → "2026-12-09  14:03:22"（-2 などは後ろに付ける）。
 * 決まった形でない名前は、.wav を取った名前 */
void clips_title(const char *name, char *out, size_t size);
/* 長さ：ms → "m:ss"（1 時間以上は "h:mm:ss"）。tenths なら 1/10 秒も（"m:ss.d"） */
void clips_format_time(long ms, bool tenths, char *out, size_t size);

#endif /* SKJAR_CLIPS_H */
