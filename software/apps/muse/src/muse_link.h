/*
 * 橋渡し（bridge/muse_bridge.py）との 1 行ずつのやり取り。届いた行で、muse_view.h の出来事を呼ぶ。
 * 行の形は README.md の「橋渡し」。橋渡しが終わってしまったら、少し待って起動し直す。
 */
#ifndef SKJAR_MUSE_LINK_H
#define SKJAR_MUSE_LINK_H

#include <stdbool.h>

void link_open(const char *command);
void link_close(void);
void link_poll(void);
bool link_send(const char *text);       /* つながっていなければ false */
void link_interrupt(void);              /* 答えを待つのをやめる（Muse の作業は止まらない） */

#endif /* SKJAR_MUSE_LINK_H */
