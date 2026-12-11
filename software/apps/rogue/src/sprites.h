/*
 * skjar-rogue のドット絵（16 × 16 ドット）。起動のときに、コードの中の文字の表と手続きで作る（画像のファイルはない）。
 *
 * 1 ドットは 0xAARRGGBB。A は 0（透明）、SPR_SOLID（ふつう：明かりで照らす）、SPR_GLOW（自分で光る：炎、
 * 溶岩、光る目。見えているマスでは明かりに関係なくそのままの色で描く）。
 */
#ifndef ROGUE_SPRITES_H
#define ROGUE_SPRITES_H

#include <stdint.h>

#include "game.h"

#define SPR       16
#define SPR_SOLID 0xFFu
#define SPR_GLOW  0xFEu

typedef struct {
    uint32_t px[SPR * SPR];
} sprite_t;

/* 地形の絵の種類 */
enum {
    TS_FLOOR,           /* 4 通り */
    TS_CORRIDOR = TS_FLOOR + 4,     /* 2 通り */
    TS_WALL_TOP = TS_CORRIDOR + 2,  /* 2 通り（上から見た岩） */
    TS_WALL_FRONT = TS_WALL_TOP + 2, /* 4 通り（手前を向いた玄武岩の柱） */
    TS_DOOR = TS_WALL_FRONT + 4,
    TS_DOWN,
    TS_UP,
    TS_WATER,           /* 4 コマ */
    TS_LAVA = TS_WATER + 4,         /* 4 コマ */
    TS_COUNT = TS_LAVA + 4,
};

void sprites_init(void);

const sprite_t *spr_tile(int ts);
const sprite_t *spr_brazier(int frame);        /* 2 コマ */
const sprite_t *spr_player(void);
const sprite_t *spr_monster(mon_kind_t k);
const sprite_t *spr_item(const game_t *g, const item_t *it);

#endif /* ROGUE_SPRITES_H */
