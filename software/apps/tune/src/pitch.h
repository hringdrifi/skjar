/*
 * 音の高さを測る（skjar-tune の中身。LVGL を使わない）。
 *
 * マイクの 48 kHz（16 ビット、モノラル）を受け取り、2 つずつ平均して 24 kHz にしてためる。
 * 測るときは、ためた最後の 1800 サンプル（75 ms）に YIN（de Cheveigné & Kawahara, 2002）を使い、
 * 周期のおおよそを出す。そのあと 48 kHz のままの音で、周期のまわりだけ差を計算し直して細かく決める
 * （24 kHz のままでは、高い音で 2 セントほどずれるため）。
 * 測れる範囲は 40 Hz〜2 kHz（ベースの E1 41 Hz からピッコロの下のほうまで）。
 */
#ifndef SKJAR_PITCH_H
#define SKJAR_PITCH_H

#include <stdbool.h>
#include <stdint.h>

#define PITCH_IN_RATE   48000   /* 受け取るサンプリングレート */
#define PITCH_RATE      24000   /* 測るときのサンプリングレート */
#define PITCH_MIN_HZ    40.0
#define PITCH_MAX_HZ    2000.0
#define PITCH_WINDOW    1200    /* YIN の窓（サンプル） */
#define PITCH_TAU_MAX   600     /* PITCH_RATE / PITCH_MIN_HZ */
#define PITCH_BUF       2048    /* PITCH_WINDOW + PITCH_TAU_MAX より大きい 2 のべき */
#define PITCH_RAW_BUF   8192    /* 48 kHz のまま（細かく決めるときの窓 ＋ 周期 ＋ 余り） */

typedef struct {
    float buf[PITCH_BUF];       /* 24 kHz の輪のバッファ（−1〜1） */
    uint32_t pos;               /* 次に書く位置（足し続ける。読むときに余りをとる） */
    uint32_t filled;            /* たまったサンプルの数（PITCH_BUF で止める） */
    float raw[PITCH_RAW_BUF];   /* 48 kHz のままの輪のバッファ（4 つの移動平均で雑音を減らしたもの） */
    uint32_t raw_pos;
    float tap[3];               /* 移動平均の、前の 3 つ */
    int half;                   /* 2 つずつ平均するときの、1 つ目を待っているか */
    float half_value;
    float d[PITCH_TAU_MAX + 2]; /* YIN の作業用 */
} pitch_t;

typedef struct {
    bool voiced;                /* 音の高さが分かったか */
    double hz;                  /* 基本周波数（voiced のとき） */
    double clarity;             /* 1 − YIN の値（1 に近いほど、はっきりした音） */
    double level_db;            /* 窓の中の大きさ（dBFS。無音で −120） */
} pitch_result_t;

void pitch_init(pitch_t *p);
/* 48 kHz のサンプルを足す */
void pitch_push(pitch_t *p, const int16_t *samples, int count);
/* ためた最後の窓で測る。gate_db より小さい音は voiced にしない */
pitch_result_t pitch_estimate(pitch_t *p, double gate_db);

/* ---- 音名 ---- */

typedef struct {
    int midi;                   /* 一番近い音（MIDI の番号。A4 = 69） */
    double cents;               /* その音からのずれ（−50〜+50） */
    int octave;                 /* 科学的音高表記のオクターブ（C4 が真ん中のド） */
    char letter;                /* 'C'〜'B' */
    bool sharp;                 /* ♯ が付くか（C♯ など。♭ では書かない） */
} note_t;

/* a4 は A4 の基準の周波数（ふつう 440 Hz） */
note_t note_from_hz(double hz, double a4);
/* 音の周波数（midi の音、基準 a4） */
double note_hz(int midi, double a4);

#endif /* SKJAR_PITCH_H */
