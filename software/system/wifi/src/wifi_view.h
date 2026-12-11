/* skjar-wifi の画面と操作（LVGL）。Wi-Fi の操作は wifi.c */
#ifndef SKJAR_WIFI_VIEW_H
#define SKJAR_WIFI_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "settings.h"

/* look：見た目（System タブの Look）。スキンと背景は呼ぶ前に出しておく（wifi_main.c）。
 * quit：Esc か、左上の × のボタンで呼ぶ */
void wifi_view_create(lv_obj_t *screen, look_t look, void (*quit)(void));

/* 10 ms ごとに呼ぶ（キーを読み、nmcli の終わりを受け取り、画面を動かす） */
void wifi_view_poll(void);

/* キーを 1 つ押したことにする（確認用の --press） */
void wifi_view_key(uint32_t key);

/* nmcli が動いていない */
bool wifi_view_idle(void);

#endif /* SKJAR_WIFI_VIEW_H */
