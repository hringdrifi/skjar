/*
 * 声で頼む：押している間だけマイクを開き、離したら橋渡しに渡す（skjar-muse 用）。
 * 録音はメモリの中だけに置き、送ったら（やめたら）消す。
 */
#ifndef SKJAR_MUSE_VOICE_H
#define SKJAR_MUSE_VOICE_H

#include <stdbool.h>

void voice_use_tone(double hz);         /* 確認用：マイクの代わりに、決まった高さの音 */
bool voice_start(void);                 /* 始められなければ false（理由は画面に出す） */
void voice_end(bool send);              /* 離した。send でなければ捨てる */
void voice_failed(const char *reason);  /* 声を送るサービスが使えない */
void voice_poll(void);
void voice_close(void);

#endif /* SKJAR_MUSE_VOICE_H */
