#include "loop_leds.h"

#include <string.h>

/* firmware/rp2040/src/keymap.rs のレイヤー3。右手側は外から内へ並ぶ。 */
static const char matrix[] = "_qwert" "-poiuy" "_asdfg" "__lkjh" "_zxcvb" "_/.,mn" "______";

enum {
    OFF = 0, WHITE = 0xffffff, ORANGE = 0xff8800, RED = 0xff0000,
    GREEN = 0x00dd66, BLUE = 0x2277ff, CYAN = 0x00ddff, DIM = 0x222233
};

static void light(uint8_t rgb[42][3], char key, unsigned color)
{
    const char *pos = strchr(matrix, key);
    if (!pos || !key)
        return;
    uint8_t *led = rgb[pos - matrix];
    led[0] = color >> 16;
    led[1] = color >> 8;
    led[2] = color;
}

static bool used(const pattern_t *p)
{
    for (int t = 0; t < ENGINE_TRACKS; t++)
        for (int i = 0; i < ENGINE_STEPS; i++)
            if (p->cells[t][i].on)
                return true;
    return false;
}

void loop_led_frame(const engine_t *e, loop_led_state_t s, uint32_t now, uint8_t rgb[42][3])
{
    memset(rgb, 0, 42 * 3);
    const pattern_t *p = &e->patterns[e->selected];
    if (s.view == LED_GRID || s.view == LED_MIXER) {
        for (int t = 0; t < ENGINE_TRACKS; t++) {
            unsigned color = t == s.track ? CYAN : DIM;
            if (e->tracks[t].mute)
                color = t == s.track ? RED : 0x880000;
            light(rgb, LOOP_TRACK_KEYS[t], color);
        }
    }
    switch (s.view) {
    case LED_GRID:
        for (int i = 0; i < ENGINE_BAR; i++) {
            int step = s.bar * ENGINE_BAR + i;
            unsigned color = step < track_length(p, s.track) && p->cells[s.track][step].on ? ORANGE : OFF;
            if (e->playing && e->current == e->selected && step == e->step)
                color = WHITE;
            light(rgb, LOOP_STEP_KEYS[i], color);
        }
        break;
    case LED_BANK:
    case LED_SONG:
        for (int i = 0; i < ENGINE_PATTERNS; i++) {
            unsigned color = used(&e->patterns[i]) ? ORANGE : DIM;
            if (s.view == LED_BANK && i == e->selected)
                color = CYAN;
            if (e->playing && i == e->current)
                color = GREEN;
            light(rgb, s.view == LED_BANK ? LOOP_STEP_KEYS[i] : 'a' + i, color);
        }
        break;
    case LED_KEYS:
        for (int i = 0; LOOP_PIANO_KEYS[i]; i++) {
            int pitch = engine_key(e, i) % 12;
            bool black = (0x54a >> pitch) & 1; /* C#, D#, F#, G#, A# */
            light(rgb, LOOP_PIANO_KEYS[i], pitch == e->key ? ORANGE :
                  e->scale ? CYAN : black ? BLUE : 0x888888);
        }
        break;
    case LED_MIXER: {
        static const unsigned fx[] = {BLUE, CYAN, ORANGE, 0xbb44ff, GREEN};
        for (int i = 0; LOOP_FX_KEYS[i]; i++)
            light(rgb, LOOP_FX_KEYS[i], e->held_fx & (1u << i) ? WHITE : fx[i]);
        break;
    }
    case LED_WAVE:
        if (e->tracks[s.track].sample.data)
            for (int i = 0; i < 8; i++)
                light(rgb, LOOP_STEP_KEYS[i], s.slice == i + 1 ? ORANGE : BLUE);
        break;
    case LED_OFF:
        break;
    }
    if (s.recording)
        light(rgb, 'r', (now / 250) % 2 ? OFF : RED);
}
