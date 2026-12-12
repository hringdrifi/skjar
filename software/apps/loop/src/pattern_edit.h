#pragma once
#include "engine.h"

#define HISTORY_DEPTH 16

typedef struct {
    pattern_t entries[HISTORY_DEPTH];
    int first, undo, redo;
} history_t;

typedef enum { COPY_NONE, COPY_STEP, COPY_BAR, COPY_TRACK, COPY_PATTERN } copy_kind_t;
typedef struct {
    copy_kind_t kind;
    pattern_t data;
    int track, index;
} pattern_clip_t;

/* The caller holds the audio lock for writes to a live pattern. */
void remember_pattern(history_t *h, const pattern_t *p);
bool restore_pattern(history_t *h, pattern_t *p, bool redo);
void copy_pattern(pattern_clip_t *clip, const pattern_t *p, copy_kind_t kind, int track, int index);
bool paste_pattern(const pattern_clip_t *clip, pattern_t *p, int track, int index);

/* track = -1 selects all tracks. The range is inclusive and zero based. */
void shift_steps(pattern_t *p, int track, int first, int last, int direction);
void random_steps(pattern_t *p, int track, int first, int last, int density, uint32_t *seed);
