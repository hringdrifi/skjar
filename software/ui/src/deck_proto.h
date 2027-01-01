/*
 * PC のブリッジとのセッションと、届くことの保証（../protocol.md の 2 章）。CM0 の側。
 * 送るのも受けるのも行の中身（"DK," の後ろ）で、線には触らない。
 */
#ifndef SKJAR_DECK_PROTO_H
#define SKJAR_DECK_PROTO_H

#include <stdbool.h>
#include <stdint.h>

/* 1 つのメッセージの長さ（CM0 → PC の 1 行 64 バイトに収まる分） */
#define DECK_MSG_MAX 37

typedef struct {
    void (*send)(const char *body);     /* 行を送る */
    void (*opened)(void);               /* 新しいセッションが始まった（前の状態は捨てる） */
    void (*closed)(void);               /* 切れた */
    void (*message)(char *msg);         /* メッセージが届いた（書き換えてよい） */
} deck_proto_callbacks_t;

void deck_proto_init(const deck_proto_callbacks_t *cb, const char *device, int cols, int rows, int image_px);
void deck_proto_receive(const char *body, uint32_t now_ms);
/* 10 ms ごとくらいに呼ぶ */
void deck_proto_tick(uint32_t now_ms);
bool deck_proto_is_open(void);

/* メッセージを送る列に入れる。urgent（ボタンとページの操作）は、ほかの待ちより先に出す。
 * つながっていないか、列がいっぱいなら false */
bool deck_proto_send(const char *msg, bool urgent, uint32_t now_ms);

/* アプリを閉じる */
void deck_proto_bye(void);

#endif
