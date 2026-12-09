/* skjar-recorder の画面と操作（LVGL）。マイクは mic.c、ファイルは wav.c と clips.c、下ごしらえは level.c */
#ifndef SKJAR_RECORDER_VIEW_H
#define SKJAR_RECORDER_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

typedef struct {
    const char *dir;            /* 録音を置くフォルダ */
    const char *conf_path;      /* ゲインを覚えるファイル（NULL なら読み書きしない） */
    const char *mic_device;     /* arecord の -D（NULL なら既定）。Windows では使わない */
    double tone_hz;             /* 0 でなければ、マイクの代わりにこの高さの音を録る（確認用） */
} recorder_options_t;

/* quit：Esc か、左上の × のボタンで呼ぶ（録音中なら、止めて保存してから） */
void recorder_view_create(lv_obj_t *screen, const recorder_options_t *opt, void (*quit)(void));

/* 10 ms ごとに呼ぶ（キーを読み、マイクを読んで書き、画面を動かす） */
void recorder_view_poll(void);

/* 録音を始める（--auto 用。キーの Space と同じ） */
void recorder_view_start(void);
/* 録音しているか */
bool recorder_view_is_recording(void);
/* 録音中なら、録った長さ（ms）。録音していなければ 0 */
uint32_t recorder_view_recording_ms(void);
/* 録音と再生を止める（録音は保存する）。終わる前に呼ぶ */
void recorder_view_shutdown(void);

#endif /* SKJAR_RECORDER_VIEW_H */
