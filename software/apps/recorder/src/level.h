/*
 * 録る音の下ごしらえ：直流を取り（ICS-43434 の出力には少し直流が乗る）、ゲインをかけ、振れ幅の最大を測る。
 * LVGL を使わない（テストする）。
 *
 * ICS-43434 の感度は −26 dBFS（94 dB SPL）なので、そのままだと話し声は −60 dBFS 前後と小さい
 * （software/os/drivers/skjar-sound/README.md）。ゲインは 0・+12・+24・+36 dB から選ぶ。あふれる分は切る。
 */
#ifndef SKJAR_LEVEL_H
#define SKJAR_LEVEL_H

#include <stdint.h>

#define LEVEL_GAIN_STEPS    4
#define LEVEL_GAIN_DEFAULT  24

typedef struct {
    int gain_db;
    float gain;
    float x1, y1;               /* 直流を取るフィルタの、1 つ前の入力と出力 */
} level_t;

void level_init(level_t *l, int gain_db);
/* 選べるゲインでなければ、いちばん近いものにする */
void level_set_gain(level_t *l, int gain_db);
/* 次のゲイン（36 の次は 0） */
int level_next_gain(int gain_db);
/* samples をその場で書き換え、振れ幅の最大（0〜32767）を返す */
int level_process(level_t *l, int16_t *samples, int count);
/* 振れ幅（0〜32767）→ dBFS（0 なら −120） */
double level_dbfs(int peak);

#endif /* SKJAR_LEVEL_H */
