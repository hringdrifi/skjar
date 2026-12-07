/*
 * Apps タブに出すアプリの一覧。アプリごとの登録ファイル（<名前>.app）を、1 つのフォルダから読む。
 *
 * 登録ファイルは software/apps/<名前>/<名前>.app に置き、インストールで <prefix>/share/skjar/apps/ に
 * 集める（ビルドのフォルダでは apps/）。中身は、設定のファイルと同じ「名前=値」を 1 行に 1 つ：
 *
 *   name=Typing                 タイルに出す名前（英数字。必須）
 *   about=Timed typing test     1〜2 行の説明
 *   exec=skjar-type             起動するコマンド（必須）。空白で区切って引数を足せる（引用符は使えない）。
 *                               パスでなければ、skjar-ui と同じフォルダ、次に PATH から探す
 *   order=10                    並び順（小さいほうが左。なければ 100。同じなら名前の順）
 *   keys=pc                     動いている間もキーを PC に送るアプリ（キーボードモード）。なければ cm0
 *   user=root                   skjar-ui と同じユーザー（root）で動かす。なければ --app-user のユーザー
 *
 * `#` で始まる行は読み飛ばす。実行ファイルが見つからないアプリは、一覧に出さない。
 */
#ifndef SKJAR_APPLIST_H
#define SKJAR_APPLIST_H

#include <stdbool.h>

#define APPLIST_MAX      24
#define APPLIST_MAX_ARGS 8

typedef struct {
    char name[40];
    char about[120];
    char exec[200];         /* 登録ファイルに書いてあるとおり */
    char path[512];         /* 見つけた実行ファイル（applist_load が入れる） */
    int order;
    bool keys_to_pc;        /* keys=pc */
    bool as_root;           /* user=root */
} app_entry_t;

/* 登録ファイルの中身を読む。name と exec がそろっていれば true */
bool applist_parse(const char *text, app_entry_t *out);

/* コマンドの 1 行を、その場で空白で区切る。argv に入れた数を返す（最後に NULL を入れる。max は NULL を含む） */
int applist_split(char *command, char **argv, int max);

/* dir の *.app を読んで、並び順に out に入れる。bin_dir は skjar-ui のあるフォルダ（NULL なら PATH だけ）。
 * 入れた数を返す。フォルダが開けなければ −1 */
int applist_load(const char *dir, const char *bin_dir, app_entry_t *out, int max);

#endif /* SKJAR_APPLIST_H */
