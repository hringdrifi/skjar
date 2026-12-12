#pragma once
#include <stdbool.h>
#include <stdint.h>
#define BINS 19
#define BLOCK 480
typedef struct {
    bool high, space, adaptive;
    unsigned edge;
    int unit;
    char marks[9];
} Reader;
typedef struct {
    int16_t samples[BLOCK * 2];
    float levels[BINS];
    int freq, strength;
    bool high;
} Detector;
const char *symbol(int i, bool jp);
const char *code(const char *token, bool jp);
int encode(const char *text, bool jp, char out[4096]);
const char *read_edge(Reader *r, bool on, unsigned ms, bool jp);
bool detect(Detector *d, const int16_t block[BLOCK], int hz, bool track);
