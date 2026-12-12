#include "morse.h"
#include <math.h>
#include <string.h>

// Kana are entered as space-separated syllables. Dakuon use a separate mark.
typedef struct {
    const char *name, *pattern;
} Entry;
static const Entry latin[] = {
    {"A", ".-"},     {"B", "-..."},   {"C", "-.-."},   {"D", "-.."},   {"E", "."},      {"F", "..-."},
    {"G", "--."},    {"H", "...."},   {"I", ".."},     {"J", ".---"},  {"K", "-.-"},    {"L", ".-.."},
    {"M", "--"},     {"N", "-."},     {"O", "---"},    {"P", ".--."},  {"Q", "--.-"},   {"R", ".-."},
    {"S", "..."},    {"T", "-"},      {"U", "..-"},    {"V", "...-"},  {"W", ".--"},    {"X", "-..-"},
    {"Y", "-.--"},   {"Z", "--.."},   {"0", "-----"},  {"1", ".----"}, {"2", "..---"},  {"3", "...--"},
    {"4", "....-"},  {"5", "....."},  {"6", "-...."},  {"7", "--..."}, {"8", "---.."},  {"9", "----."},
    {".", ".-.-.-"}, {",", "--..--"}, {"?", "..--.."}, {"/", "-..-."}, {"-", "-....-"}, {0}};
static const Entry kana[] = {{"I", ".-"},     {"RO", ".-.-"},   {"HA", "-..."},
                             {"NI", "-.-."},  {"HO", "-.."},    {"HE", "."},
                             {"TO", "..-.."}, {"CHI", "..-."},  {"RI", "--."},
                             {"NU", "...."},  {"RU", "-.--."},  {"WO", ".---"},
                             {"WA", "-.-"},   {"KA", ".-.."},   {"YO", "--"},
                             {"TA", "-."},    {"RE", "---"},    {"SO", "---."},
                             {"TSU", ".--."}, {"NE", "--.-"},   {"NA", ".-."},
                             {"RA", "..."},   {"MU", "-"},      {"U", "..-"},
                             {"WI", ".-..-"}, {"NO", "..--"},   {"O", ".-..."},
                             {"KU", "...-"},  {"YA", ".--"},    {"MA", "-..-"},
                             {"KE", "-.--"},  {"FU", "--.."},   {"KO", "----"},
                             {"E", "-.---"},  {"TE", ".-.--"},  {"A", "--.--"},
                             {"SA", "-.-.-"}, {"KI", "-.-.."},  {"YU", "-..--"},
                             {"ME", "-...-"}, {"MI", "..-.-"},  {"SHI", "--.-."},
                             {"WE", ".--.."}, {"HI", "--..-"},  {"MO", "-..-."},
                             {"SE", ".---."}, {"SU", "---.-"},  {"N", ".-.-."},
                             {"DAKU", ".."},  {"HAN", "..--."}, {"-", ".--.-"},
                             {",", ".-.-.-"}, {"0", "-----"},   {"1", ".----"},
                             {"2", "..---"},  {"3", "...--"},   {"4", "....-"},
                             {"5", "....."},  {"6", "-...."},   {"7", "--..."},
                             {"8", "---.."},  {"9", "----."},   {0}};
const char *symbol(int i, bool jp) { return (jp ? kana : latin)[i].name; }
const char *code(const char *token, bool jp)
{
    for (const Entry *e = jp ? kana : latin; e->name; e++)
        if (!strcmp(token, e->name))
            return e->pattern;
    return NULL;
}
// One byte per dit, including the inter-element, character and word gaps.
int encode(const char *text, bool jp, char out[4096])
{
    int n = 0, gap = 0;
    while (*text) {
        if (*text == ' ' || (jp && *text == '/')) {
            if (n && (!jp || *text == '/'))
                gap = 7;
            text++;
            continue;
        }
        char token[8] = {0};
        int k = 0;
        do {
            if (k == 7)
                return -1;
            token[k++] = *text++;
        } while (jp && *text && *text != ' ' && *text != '/');
        const char *p = code(token, jp);
        if (!p || n > 4056)
            return -1;
        memset(out + n, 0, gap);
        n += gap;
        for (; *p; p++) {
            int len = *p == '-' ? 3 : 1;
            memset(out + n, 1, len);
            n += len;
            if (p[1])
                out[n++] = 0;
        }
        gap = 3;
    }
    return n;
}
const char *read_edge(Reader *r, bool on, unsigned ms, bool jp)
{
    unsigned duration = ms - r->edge;
    const char *result = NULL;
    size_t n = strlen(r->marks);
    if (!r->high) {
        if (n && duration >= 2u * r->unit) {
            result = "?";
            for (const Entry *e = jp ? kana : latin; e->name; e++)
                if (!strcmp(e->pattern, r->marks)) {
                    result = e->name;
                    break;
                }
            r->marks[0] = 0;
            r->space = true;
        } else if (r->space && duration >= 5u * r->unit) {
            result = " ";
            r->space = false;
        }
        if (on)
            r->space = false;
    } else if (!on && duration >= 10) {
        bool dash = duration >= 2u * r->unit;
        if (n < 8) {
            r->marks[n] = dash ? '-' : '.';
            r->marks[n + 1] = 0;
        }
        if (r->adaptive) {
            int estimate = duration / (dash ? 3 : 1);
            if (estimate >= 25 && estimate <= 260)
                r->unit = (2 * r->unit + (estimate < 30 ? 30 : estimate > 240 ? 240 : estimate)) / 3;
        }
    }
    if (on != r->high) {
        r->edge = ms;
        r->high = on;
    }
    return result;
}
// 20 ms Goertzel windows at 50 Hz spacing, advanced by 10 ms.
bool detect(Detector *d, const int16_t block[BLOCK], int hz, bool track)
{
    memcpy(d->samples, d->samples + BLOCK, BLOCK * sizeof *block);
    memcpy(d->samples + BLOCK, block, BLOCK * sizeof *block);
    // Weight the center to keep quiet gaps between fast dots distinct.
    float weighted[2 * BLOCK];
    for (int i = 0; i < 2 * BLOCK; i++) {
        float x = (i - BLOCK) / (float)BLOCK;
        weighted[i] = d->samples[i] * (2.f - 2.f * fabsf(x));
    }
    int peak = 0;
    float sum = 0;
    for (int k = 0; k < BINS; k++) {
        float c = 2 * cosf(6.2831853f * (300 + 50 * k) / 48000), a = 0, b = 0;
        for (int i = 0; i < 2 * BLOCK; i++) {
            float v = weighted[i] + c * a - b;
            b = a;
            a = v;
        }
        float power = (a * a + b * b - c * a * b) / (BLOCK * BLOCK);
        d->levels[k] = sqrtf(fmaxf(0, power));
        sum += d->levels[k];
        if (d->levels[k] > d->levels[peak])
            peak = k;
    }
    int bin = track ? peak : (hz - 300) / 50;
    d->strength = (int)d->levels[bin];
    d->high = d->strength > (d->high ? 180 : 320) && d->strength * 3.2f > sum;
    if (d->high)
        d->freq = 300 + 50 * bin;
    return d->high;
}
