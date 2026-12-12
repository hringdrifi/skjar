/*
 * skjar-loop の画面と操作（キー、タッチ、マイクで録る、サンプルを読む、プロジェクトの保存）。
 */
#ifndef SKJAR_LOOP_VIEW_H
#define SKJAR_LOOP_VIEW_H

#include <stdint.h>

#include "lvgl.h"

#include "engine.h"

typedef struct {
    const char *project_file;   /* プロジェクトを保存するファイル。NULL なら保存しない（確認用の画面の写し） */
    const char *sample_dir;     /* サンプルを読む・録った音を置くフォルダ */
    const char *mic_device;     /* 録音のデバイス（arecord の -D）。NULL なら既定 */
    bool midi_in;
    double mic_tone;            /* 0 でなければ、マイクの代わりにこの高さの音を録る（確認用） */
} loop_options_t;

void loop_view_create(lv_obj_t *screen, engine_t *e, const loop_options_t *o, void (*quit)(void));
/* 定期的に呼ぶ：キーを読み、録音を進め、再生の位置と光を描き直し、変わっていれば少し待って保存する */
void loop_view_step(uint32_t dt_ms);
void loop_view_leds(uint32_t now, uint8_t rgb[42][3]);
/* キーを 1 つ渡す（確認用。ふだんは keys_source から届く） */
void loop_view_key(uint32_t key);
void loop_view_set_status(const char *s);
/* いま保存する（終わるとき） */
void loop_view_save(void);

#endif /* SKJAR_LOOP_VIEW_H */
