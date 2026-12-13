/*
 * SSH の接続先の一覧。起動したときの選ぶ画面に出す。並びは次のとおりで、同じものは 1 つにまとめる。
 *   1. 前に繋いだ所（新しい順。設定のフォルダの term.hosts に、1 行に 1 つ。20 まで）
 *   2. ~/.ssh/config の Host（* ? ! を含む型は除く）
 *   3. term.conf の host=
 * 接続先は ssh にそのまま渡す（user@host、host、~/.ssh/config の名前。空白は使えない）。
 */
#ifndef SKJAR_TERM_HOSTS_H
#define SKJAR_TERM_HOSTS_H

#include <stdbool.h>

#define HOSTS_MAX 64
#define HOSTS_LEN 128

/* recent_path：term.hosts の場所。ssh_config：NULL なら ~/.ssh/config */
void hosts_load(const char *recent_path, const char *ssh_config);
/* term.conf の host= を足す（hosts_load のあと） */
void hosts_add(const char *dest);

int hosts_count(void);
const char *hosts_get(int i);
/* 前に繋いだ所なら true（Delete で一覧から消せる） */
bool hosts_is_recent(int i);

/* 繋いだ：前に繋いだ所の先頭に置いて、term.hosts に書く */
void hosts_used(const char *dest);
/* 前に繋いだ所から消して、term.hosts に書く */
void hosts_forget(const char *dest);

/* ssh に渡せる形なら true（空でなく、空白や制御文字がなく、- で始まらない） */
bool hosts_valid(const char *dest);

#endif /* SKJAR_TERM_HOSTS_H */
