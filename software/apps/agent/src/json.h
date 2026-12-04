/*
 * 小さな JSON の読み書き（skjar-agent がブリッジとやり取りする行のため。software/apps/agent/protocol.md）。
 *
 * 木は作らない。1 行の文字列の中を指すポインタ（値の先頭）で扱い、欲しいメンバーをその場で探す。
 * 壊れた入力では NULL や false を返す。
 */
#ifndef SKJAR_JSON_H
#define SKJAR_JSON_H

#include <stdbool.h>
#include <stddef.h>

/* 値（空白は読み飛ばす）の次の位置。壊れていれば NULL */
const char *json_end(const char *value);

/* オブジェクトのメンバーの値の先頭。なければ NULL（入れ子の中は探さない） */
const char *json_member(const char *object, const char *key);

/* 文字列の値を UTF-8 で out に入れる（入り切らなければ、文字の切れ目で切る）。文字列でなければ false */
bool json_string(const char *value, char *out, size_t size);

/* メンバーを取り出す。なければ、文字列は空で false、ほかは fallback */
bool json_get_string(const char *object, const char *key, char *out, size_t size);
bool json_get_bool(const char *object, const char *key, bool fallback);
double json_get_number(const char *object, const char *key, double fallback);

/* メンバーの文字列が text と同じか */
bool json_member_is(const char *object, const char *key, const char *text);

/* 配列の要素をたどる。なくなったら NULL */
const char *json_array_first(const char *array);
const char *json_array_next(const char *element);

/* text を JSON の文字列（引用符つき）にして out に入れる。入り切らなければ false（out は空の "" ） */
bool json_quote(const char *text, char *out, size_t size);

#endif /* SKJAR_JSON_H */
