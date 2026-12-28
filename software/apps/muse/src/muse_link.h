/*
 * 橋渡し（bridge/muse_bridge.py）との 1 行ずつのやり取り。届いた行で、muse_view.h の出来事を呼ぶ。
 * 行の形は README.md の「橋渡し」。橋渡しが終わってしまったら、少し待って起動し直す。
 */
#ifndef SKJAR_MUSE_LINK_H
#define SKJAR_MUSE_LINK_H

#include <stdbool.h>
#include <stdint.h>

void muse_link_open(const char *command);
void muse_link_close(void);
void muse_link_poll(void);
bool muse_link_send(const char *text);       /* つながっていなければ false */
/* 声：始めたときに muse_link_voice_start、終わったら 16 kHz の録音を渡すか、やめる */
bool muse_link_voice_start(void);
bool muse_link_voice_send(const int16_t *samples, int count);
void muse_link_voice_cancel(void);
void muse_link_older(void);                  /* もっと前の会話を頼む。読んでいる途中や、もう無いときは何もしない */
void muse_link_interrupt(void);              /* 答えを待つのをやめる（Muse の作業は止まらない） */

#endif /* SKJAR_MUSE_LINK_H */
