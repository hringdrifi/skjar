#pragma once
#include <stdbool.h>

bool midi_open(const char *port);
void midi_send(int status, int note, int velocity);
void midi_close(void);

bool midi_input_open(const char *port);
bool midi_input_read(int *status, int *note, int *velocity);
void midi_input_close(void);
