#ifndef SKJAR_AGENT_IME_H
#define SKJAR_AGENT_IME_H
#include "lvgl.h"

void agent_ime_create(lv_obj_t *chat, lv_obj_t *bar, lv_obj_t *field, lv_obj_t *send,
                      const lv_font_t *font, int left, int width, int bottom, bool learn);
void agent_ime_close(void);
void agent_ime_cancel(void);
void agent_ime_pause(bool paused);
bool agent_ime_key(uint32_t key);
bool agent_ime_composing(void);
#endif
