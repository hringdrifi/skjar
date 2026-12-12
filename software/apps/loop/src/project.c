#include "project.h"

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>

/* パラメーターの保存の名前（"TUNE" → "tune"） */
static void lower(const char *s, char *out, size_t size)
{
    size_t i = 0;
    for (; s[i] && i + 1 < size; i++)
        out[i] = (char)tolower((unsigned char)s[i]);
    out[i] = '\0';
}

bool project_save(const char *file, const engine_t *e, project_paths_t paths)
{
    FILE *f = fopen(file, "w");
    if (!f)
        return false;
    fprintf(f, "selected=%d\n", e->selected);
    fprintf(f, "live=%d,%d,%d,%d,%d\n", e->key, e->scale, e->octave, e->chord, e->quantize);
    fprintf(f, "mode=%d\nchain=", e->mode);
    for (int i = 0; i < e->chain_len; i++)
        fputc('A' + e->chain[i], f);
    fputc('\n', f);
    fprintf(f, "tempo=%d\n", e->tempo);
    fprintf(f, "swing=%d\n", e->swing);
    for (int t = 0; t < ENGINE_TRACKS; t++) {
        const track_t *tr = &e->tracks[t];
        fprintf(f, "track%d.sound=%d\n", t + 1, tr->sound);
        fprintf(f, "track%d.volume=%d\n", t + 1, tr->volume);
        fprintf(f, "track%d.mute=%d\n", t + 1, tr->mute ? 1 : 0);
        for (int k = 0; k < engine_param_count(tr->sound); k++) {
            char name[16];
            lower(engine_param_def(tr->sound, k)->name, name, sizeof name);
            fprintf(f, "track%d.%s=%d\n", t + 1, name, tr->param[k]);
        }
        const int *fx = tr->fx.value;
        fprintf(f, "track%d.fx=%d,%d,%d,%d,%d,%d\n", t + 1, fx[FX_LOW], fx[FX_HIGH],
                fx[FX_DRIVE], fx[FX_DELAY], fx[FX_ROOM], fx[FX_PAN]);
        if (tr->choke)
            fprintf(f, "track%d.choke=%d\n", t + 1, tr->choke);
        if (tr->trim_in || tr->trim_out)
            fprintf(f, "track%d.trim=%d,%d\n", t + 1, tr->trim_in, tr->trim_out);
        if (paths[t][0])
            fprintf(f, "track%d.sample=%s\n", t + 1, paths[t]);
    }
    for (int p = 0; p < ENGINE_PATTERNS; p++) {
        const pattern_t *pattern = &e->patterns[p];
        fprintf(f, "pattern%c.length=%d\n", 'A' + p, pattern->length);
        for (int t = 0; t < ENGINE_TRACKS; t++) {
            if (pattern->lengths[t])
                fprintf(f, "pattern%c.track%d=%d\n", 'A' + p, t + 1, pattern->lengths[t]);
            for (int i = 0; i < ENGINE_STEPS; i++) {
                step_t v = pattern->cells[t][i];
                if (!v.on && v.note == 60 && v.velocity == 127 && v.gate == 0 &&
                    v.chance == 100 && v.repeats == 1 && !v.timing && !v.every && !v.lock_mask && !v.slice && !v.chord)
                    continue;
                fprintf(f, "pattern%c.%d.%d=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n", 'A' + p, t + 1,
                        i + 1, v.on, v.note, v.velocity, v.gate, v.chance, v.repeats,
                        v.timing, v.every, v.lock_sound, v.lock_mask,
                        v.locks[0], v.locks[1], v.locks[2], v.locks[3], v.slice, v.chord);
            }
        }
    }
    bool ok = !ferror(f);
    return fclose(f) == 0 && ok;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

bool project_load(const char *file, engine_t *e, project_paths_t paths)
{
    FILE *f = fopen(file, "r");
    if (!f)
        return false;
    for (int t = 0; t < ENGINE_TRACKS; t++)
        paths[t][0] = '\0';
    char line[PROJECT_PATH_MAX + 64];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#')
            continue;
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;
        int t;
        char field[16];
        if (!strcmp(key, "live")) {
            int k, scale, octave, chord, q;
            if (sscanf(val, "%d,%d,%d,%d,%d", &k, &scale, &octave, &chord, &q) == 5) {
                e->key = clampi(k, 0, 11);
                e->scale = clampi(scale, 0, 3);
                e->octave = clampi(octave, 0, 5);
                e->chord = clampi(chord, 0, 3);
                e->quantize = clampi(q, 0, 2);
            }
        } else if (!strcmp(key, "mode")) {
            e->mode = clampi(atoi(val), 0, 2);
        } else if (!strcmp(key, "chain")) {
            e->chain_len = 0;
            while (*val >= 'A' && *val <= 'P' && e->chain_len < 16)
                e->chain[e->chain_len++] = *val++ - 'A';
        } else if (strcmp(key, "selected") == 0) {
            engine_select(e, atoi(val));
        } else if (strncmp(key, "pattern", 7) == 0 && key[7] >= 'A' &&
                   key[7] < 'A' + ENGINE_PATTERNS && key[8] == '.') {
            pattern_t *p = &e->patterns[key[7] - 'A'];
            int i, on, note, velocity, gate, chance, repeats;
            if (strcmp(key + 9, "length") == 0) {
                int len = atoi(val);
                if (len >= ENGINE_BAR && len <= ENGINE_STEPS && len % ENGINE_BAR == 0)
                    p->length = len;
            } else if (sscanf(key + 9, "track%d", &t) == 1 && t >= 1 && t <= ENGINE_TRACKS) {
                p->lengths[t - 1] = clampi(atoi(val), 0, ENGINE_STEPS);
            } else if (sscanf(key + 9, "%d.%d", &t, &i) == 2 &&
                       t >= 1 && t <= ENGINE_TRACKS && i >= 1 && i <= ENGINE_STEPS) {
                int timing, every, sound, mask, locks[ENGINE_PARAMS], slice, chord;
                int n = sscanf(val, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                               &on, &note, &velocity, &gate, &chance, &repeats,
                               &timing, &every, &sound, &mask, locks, locks+1, locks+2, locks+3, &slice, &chord);
                if (n < 6)
                    continue;
                step_t v = {
                    .on = on != 0, .note = clampi(note, 0, 127), .velocity = clampi(velocity, 1, 127),
                    .gate = clampi(gate, 0, 100), .chance = clampi(chance, 0, 100),
                    .repeats = clampi(repeats, 1, 8)
                };
                if (n == 16 && chord >= 1 && chord <= 3)
                    v.chord = chord;
                if (n >= 15 && slice >= 1 && slice <= ENGINE_TRACKS)
                    v.slice = slice;
                if (n >= 14) {
                    v.timing = clampi(timing, -20, 20);
                    v.every = every < 2 ? 0 : clampi(every, 2, 8);
                    if (sound >= 0 && sound < SOUND_COUNT && mask > 0) {
                        v.lock_sound = sound;
                        for (int k = 0; k < ENGINE_PARAMS; k++) {
                            const param_def_t *d = engine_param_def(sound, k);
                            if (d && (mask & (1 << k))) {
                                v.lock_mask |= 1 << k;
                                v.locks[k] = clampi(locks[k], d->min, d->max);
                            }
                        }
                    }
                }
                p->cells[t - 1][i - 1] = v;
            }
        } else if (strcmp(key, "length") == 0) {
            /* Single-pattern projects load into A. */
            int len = atoi(val);
            if (len >= ENGINE_BAR && len <= ENGINE_STEPS && len % ENGINE_BAR == 0)
                e->patterns[0].length = len;
        } else if (strcmp(key, "tempo") == 0) {
            engine_set_tempo(e, atoi(val));
        } else if (strcmp(key, "swing") == 0) {
            engine_set_swing(e, atoi(val));
        } else if (sscanf(key, "track%d.%15s", &t, field) == 2 && t >= 1 && t <= ENGINE_TRACKS) {
            track_t *tr = &e->tracks[t - 1];
            if (strcmp(field, "sound") == 0) {
                engine_set_sound(e, t - 1, atoi(val));
            } else if (strcmp(field, "notes") == 0 && (strlen(val) == 128 || strlen(val) == ENGINE_STEPS * 2)) {
                int count = (int)strlen(val) / 2;
                for (int s = 0; s < count; s++) {
                    unsigned note;
                    if (sscanf(val + s * 2, "%2x", &note) == 1 && note < 128)
                        e->patterns[0].cells[t - 1][s].note = (uint8_t)note;
                }
            } else if (strcmp(field, "steps") == 0) {
                size_t n = strlen(val);
                for (int s = 0; s < ENGINE_STEPS; s++)
                    e->patterns[0].cells[t - 1][s].on = (size_t)s < n && (val[s] == 'x' || val[s] == 'X');
            } else if (strcmp(field, "fx") == 0) {
                int v[FX_COUNT];
                if (sscanf(val, "%d,%d,%d,%d,%d,%d", v, v+1, v+2, v+3, v+4, v+5) == FX_COUNT)
                    for (int k = 0; k < FX_COUNT; k++)
                        fx_set(&tr->fx, k, v[k]);
            } else if (strcmp(field, "choke") == 0) {
                tr->choke = clampi(atoi(val), 0, ENGINE_TRACKS);
            } else if (strcmp(field, "trim") == 0) {
                int start, end;
                if (sscanf(val, "%d,%d", &start, &end) == 2 && start >= 0 &&
                    start < ENGINE_SAMPLE_MAX && (!end || (end > start && end <= ENGINE_SAMPLE_MAX))) {
                    tr->trim_in = start;
                    tr->trim_out = end;
                }
            } else if (strcmp(field, "volume") == 0) {
                tr->volume = clampi(atoi(val), 0, ENGINE_VOLUME_MAX);
            } else if (strcmp(field, "mute") == 0) {
                tr->mute = atoi(val) != 0;
            } else if (strcmp(field, "sample") == 0) {
                snprintf(paths[t - 1], PROJECT_PATH_MAX, "%s", val);
            } else {
                for (int k = 0; k < engine_param_count(tr->sound); k++) {
                    char name[16];
                    lower(engine_param_def(tr->sound, k)->name, name, sizeof name);
                    if (strcmp(field, name) == 0)
                        engine_set_param(e, t - 1, k, atoi(val));
                }
            }
        }
    }
    fclose(f);
    return true;
}
