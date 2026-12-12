#include "pattern_edit.h"
#include <string.h>

void remember_pattern(history_t *h, const pattern_t *p)
{
    if (h->undo == HISTORY_DEPTH) {
        h->first = (h->first + 1) % HISTORY_DEPTH;
        h->undo--;
    }
    h->entries[(h->first + h->undo) % HISTORY_DEPTH] = *p;
    h->undo++;
    h->redo = 0;
}

bool restore_pattern(history_t *h, pattern_t *p, bool redo)
{
    if (redo ? !h->redo : !h->undo)
        return false;
    int slot = (h->first + h->undo - (redo ? 0 : 1)) % HISTORY_DEPTH;
    pattern_t temp = *p;
    *p = h->entries[slot];
    h->entries[slot] = temp;
    h->undo += redo ? 1 : -1;
    h->redo += redo ? -1 : 1;
    return true;
}

void copy_pattern(pattern_clip_t *clip, const pattern_t *p, copy_kind_t kind, int track, int index)
{
    clip->kind = kind;
    clip->data = *p;
    clip->track = track;
    clip->index = index;
}

bool paste_pattern(const pattern_clip_t *clip, pattern_t *p, int track, int index)
{
    int from = clip->index / ENGINE_BAR * ENGINE_BAR;
    int to = index / ENGINE_BAR * ENGINE_BAR;
    switch (clip->kind) {
    case COPY_STEP:
        p->cells[track][index] = clip->data.cells[clip->track][clip->index];
        break;
    case COPY_BAR:
        for (int t = 0; t < ENGINE_TRACKS; t++)
            memcpy(&p->cells[t][to], &clip->data.cells[t][from], ENGINE_BAR * sizeof(step_t));
        break;
    case COPY_TRACK:
        p->lengths[track] = clip->data.lengths[clip->track];
        memcpy(p->cells[track], clip->data.cells[clip->track], sizeof p->cells[track]);
        break;
    case COPY_PATTERN:
        *p = clip->data;
        break;
    default:
        return false;
    }
    return true;
}

void shift_steps(pattern_t *p, int track, int first, int last, int direction)
{
    if (first < 0 || last >= p->length || first >= last)
        return;
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        if (track != -1 && t != track)
            continue;
        step_t *row = p->cells[t];
        size_t bytes = (size_t)(last - first) * sizeof(step_t);
        if (direction < 0) {
            step_t saved = row[first];
            memmove(row + first, row + first + 1, bytes);
            row[last] = saved;
        } else {
            step_t saved = row[last];
            memmove(row + first + 1, row + first, bytes);
            row[first] = saved;
        }
    }
}

void random_steps(pattern_t *p, int track, int first, int last, int density, uint32_t *seed)
{
    if (first < 0 || last >= p->length || first > last)
        return;
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        if (track != -1 && t != track)
            continue;
        for (int i = first; i <= last; i++) {
            *seed = *seed * 1664525u + 1013904223u;
            p->cells[t][i].on = (int)((*seed >> 16) % 100) < density;
        }
    }
}
