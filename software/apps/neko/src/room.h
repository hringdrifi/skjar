/*
 * 部屋のドット絵（LVGL を使わない）。画面を部屋に見立てる：ROOM_W × ROOM_H ドットに描き、
 * neko_main.c が ROOM_SCALE 倍して 1920 × 480 に出す。
 *
 * 画素は 0x00RRGGBB。窓の外は時刻で昼と夜が替わり、壁の時計は今の時刻を指す。夜は部屋が少し暗くなり、
 * ランプのまわりだけ明るい。
 */
#ifndef SKJAR_ROOM_H
#define SKJAR_ROOM_H

#include <stdbool.h>
#include <stdint.h>

#define ROOM_W 320
#define ROOM_H 80
#define ROOM_SCALE 6

/* 床の上で子猫が立つ高さ（スプライトのいちばん下の行）と、家具の場所（子猫の中心の x） */
#define ROOM_FLOOR_Y   69
#define ROOM_WALK_MIN  40
#define ROOM_WALK_MAX  200
#define ROOM_BED_X     80
#define ROOM_BED_Y     71
#define ROOM_BOWL_X    208

/* 部屋を fb（ROOM_W × ROOM_H）に描く。hour（0〜23）と minute は時計と昼夜に使う */
void room_draw(uint32_t *fb, int hour, int minute);

/* fb の四角を塗る・点を打つ（はみ出した分は捨てる。kitten.c も使う） */
void room_rect(uint32_t *fb, int x0, int y0, int x1, int y1, uint32_t rgb);
void room_dot(uint32_t *fb, int x, int y, uint32_t rgb);

#endif /* SKJAR_ROOM_H */
