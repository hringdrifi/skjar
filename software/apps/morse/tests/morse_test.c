#include "../src/morse.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "failed at %d: %s\n", __LINE__, #x);                                             \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
static int roundtrip(const char *s, bool jp, int unit, int freq, bool automatic)
{
    Reader r = {.unit = unit, .adaptive = automatic};
    Detector d = {0};
    char bits[4096], out[256] = {0};
    int n = encode(s, jp, bits);
    CHECK(n > 0);
    float gain = 0;
    for (int t = 0; t < n * unit + 4 * unit; t += 10) {
        int16_t block[BLOCK] = {0};
        for (int i = 0; i < BLOCK; i++) {
            int sample = i + t * 48;
            int index = sample / (48 * unit);
            gain += ((index < n && bits[index]) - gain) * 0.025f;
            block[i] = (int16_t)(6000 * gain * sin(6.283185307 * sample * freq / 48000));
        }
        const char *c = read_edge(&r, detect(&d, block, freq, automatic), t, jp);
        if (c) {
            if (jp && *out)
                strcat(out, " ");
            strcat(out, c);
        }
    }
    if (strcmp(s, out))
        fprintf(stderr, "%s -> %s\n", s, out);
    CHECK(!strcmp(s, out));
    return 0;
}
int main(void)
{
    char bits[4096];
    CHECK(encode("SOS", false, bits) == 27);
    CHECK(encode("E E", false, bits) == 9);
    CHECK(encode("XXX", true, bits) == -1);
    CHECK(!roundtrip("KA DAKU 7 3", true, 60, 700, true));
    Detector silent = {0};
    int16_t zero[BLOCK] = {0};
    CHECK(!detect(&silent, zero, 700, true));
    CHECK(!roundtrip("SOS 73", false, 60, 700, true));
    CHECK(!roundtrip("SOS CQ 123", false, 41, 300, true));
    CHECK(!roundtrip("CQ", false, 30, 1200, false));
    CHECK(!roundtrip("KO N NI CHI WA", true, 80, 300, true));
    CHECK(!roundtrip("SKJAR", false, 240, 850, false));
    return 0;
}
