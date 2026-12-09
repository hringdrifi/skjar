/*
 * .wav（PCM、16 ビット、モノラル）を書く・長さを読む。LVGL を使わない（テストする）。
 *
 * 書いている途中でも、1 秒ごとに頭（RIFF と data の大きさ）を書き直す。電池が切れたり落ちたりしても、
 * それまでの分は .wav として開ける。
 */
#ifndef SKJAR_WAV_H
#define SKJAR_WAV_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    FILE *f;
    uint32_t rate;
    uint32_t samples;           /* 書いたサンプルの数 */
    uint32_t unsynced;          /* 頭を書き直してから書いたサンプルの数 */
} wav_writer_t;

/* 開けたら true（頭を書く） */
bool wav_open(wav_writer_t *w, const char *path, uint32_t rate);
/* 書けたら true */
bool wav_write(wav_writer_t *w, const int16_t *samples, int count);
/* 頭を書き直して閉じる。書けたら true */
bool wav_close(wav_writer_t *w);

/* .wav の情報。読めたら true。data の大きさが 0 か壊れていれば（書いている途中で落ちた）、ファイルの残りを data とみなす */
typedef struct {
    uint32_t rate;
    int channels;
    int bits;
    uint32_t data_offset;       /* data の始まり（ファイルの頭から） */
    uint32_t frames;            /* 1 チャンネルあたりのサンプルの数 */
} wav_info_t;
bool wav_read_info(const char *path, wav_info_t *info);

/* 長さ（ms）。読めなければ −1 */
long wav_duration_ms(const char *path);

/* 波形の概略：count 個の区間に分け、それぞれの区間の一部を読んで、振れ幅の最大（0〜32767）を peaks に入れる
 * （長いファイルでも、区間ごとに 1 か所だけ読む）。16 ビットのときだけ。読めたら true */
bool wav_overview(const char *path, int count, uint16_t *peaks);

#endif /* SKJAR_WAV_H */
