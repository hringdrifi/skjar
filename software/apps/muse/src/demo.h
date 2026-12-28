/*
 * 決まった会話を流すデモ（--demo）。Muse にはつながない。
 * 届く順番と間合いをまねて、muse_view.h の出来事を呼ぶ。本物とのやり取りは muse_link.c。
 */
#ifndef SKJAR_MUSE_DEMO_H
#define SKJAR_MUSE_DEMO_H

#include <stdbool.h>

void demo_next(void);                       /* 次の場面。依頼の文も決まっている */
bool demo_send(const char *request);        /* 打った依頼で、次の場面を流す */
void demo_approve(const char *decision);
void demo_interrupt(void);
void demo_poll(void);

#endif /* SKJAR_MUSE_DEMO_H */
