#ifndef WRITE_ANTHY_BACKEND_H
#define WRITE_ANTHY_BACKEND_H

#include "kkc.h"

void backend_close(kkc_t *k);
bool backend_convert(kkc_t *k);
void backend_resize(kkc_t *k, int delta);
void backend_commit(kkc_t *k);

#endif
