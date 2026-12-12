#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The first five parameters also correspond to the momentary pads. */
enum { FX_LOW, FX_HIGH, FX_DRIVE, FX_DELAY, FX_ROOM, FX_PAN, FX_COUNT };
typedef struct {
    int value[FX_COUNT];
    float low, high, low_coef, high_coef;
} channel_fx_t;

typedef struct {
    float dry[2], delay[2], room[2];
} mix_frame_t;

typedef struct fx_rack fx_rack_t;
fx_rack_t *fx_create(void);
void fx_set(channel_fx_t *fx, int param, int value);
int fx_frequency(int param, int amount);
void fx_channel(channel_fx_t *fx, float input, mix_frame_t *mix);
void fx_returns(fx_rack_t *rack, mix_frame_t *mix, int delay_frames, unsigned held);
