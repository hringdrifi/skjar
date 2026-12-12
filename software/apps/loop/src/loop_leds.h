#pragma once

#include "engine.h"

#define LOOP_STEP_KEYS  "qwertyuiasdfghjk"
#define LOOP_TRACK_KEYS "zxcvbnm,"
#define LOOP_PIANO_KEYS "awsedftgyhujk"
#define LOOP_FX_KEYS    "qwert"

typedef enum {
    LED_GRID, LED_BANK, LED_KEYS, LED_SONG, LED_MIXER, LED_WAVE, LED_OFF
} led_page_t;

typedef struct {
    led_page_t view;
    int track, bar, slice;
    bool recording;
} loop_led_state_t;

/* RMK の物理マトリクス順。呼び出し側でエンジンをロックする。 */
void loop_led_frame(const engine_t *e, loop_led_state_t state, uint32_t now, uint8_t rgb[42][3]);
