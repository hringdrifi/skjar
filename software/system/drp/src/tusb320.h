/*
 * TUSB320LAI（Port B の CC。docs/schematic/power.md の 8 章）のレジスタの読み書きの中身。
 * I²C を触らない計算だけを置き、どの OS でもテストできるようにする。
 *
 * レジスタは TI のデータシート SLLSEQ8D（TUSB320LAI, TUSB320HAI）の 7.5 章：
 *   0x00〜0x07  DEVICE_ID：0x00 から順に "023BSUT\0"（0x07 から読むと "\0TUSB320"）
 *   0x09        7:6 ATTACHED_STATE、5 CABLE_DIR、4 INTERRUPT_STATUS（1 を書いて消す）、2:1 DRP_DUTY_CYCLE、
 *               0 DISABLE_UFP_ACCESSORY
 *   0x0A        7:6 DEBOUNCE、5:4 MODE_SELECT、3 I2C_SOFT_RESET、2:1 SOURCE_PREF、0 DISABLE_TERM
 * モードを変える手順（7.3.2）：DISABLE_TERM を 1 にする → MODE_SELECT を変える → 5 ms 待つ → DISABLE_TERM を 0 に戻す
 */
#ifndef SKJAR_TUSB320_H
#define SKJAR_TUSB320_H

#include <stdbool.h>
#include <stdint.h>

#define TUSB320_ADDR 0x47           /* ADDR を GND につないだとき */
#define TUSB320_REG_ID 0x00         /* 0x00〜0x07 */
#define TUSB320_ID_LEN 8
#define TUSB320_REG_STATUS 0x09
#define TUSB320_REG_CONTROL 0x0A
#define TUSB320_TERM_WAIT_MS 5      /* MODE_SELECT を変えてから DISABLE_TERM を戻すまで */

/* 0x09 */
#define TUSB320_INTERRUPT_STATUS 0x10

/* 0x0A */
#define TUSB320_DEBOUNCE_MASK 0xC0
#define TUSB320_MODE_SHIFT 4
#define TUSB320_MODE_MASK 0x30
#define TUSB320_SOFT_RESET 0x08
#define TUSB320_PREF_SHIFT 1
#define TUSB320_PREF_MASK 0x06
#define TUSB320_DISABLE_TERM 0x01

typedef enum {
    TUSB320_MODE_PORT = 0,  /* PORT ピンのまま（SKJÁR は GND なので UFP） */
    TUSB320_MODE_UFP = 1,
    TUSB320_MODE_DFP = 2,
    TUSB320_MODE_DRP = 3,
} tusb320_mode_t;

typedef enum {
    TUSB320_PREF_STANDARD = 0,
    TUSB320_PREF_TRY_SNK = 1,
    TUSB320_PREF_TRY_SRC = 3,
} tusb320_pref_t;

typedef enum {
    TUSB320_ATTACHED_NONE = 0,
    TUSB320_ATTACHED_SRC = 1,       /* こちらがソース（DFP）：機器がつながり、CM0 がホスト */
    TUSB320_ATTACHED_SNK = 2,       /* こちらがシンク（UFP）：PC か充電器 */
    TUSB320_ATTACHED_ACCESSORY = 3,
} tusb320_attached_t;

/* 0x00〜0x07 が TUSB320 のものか */
bool tusb320_id_ok(const uint8_t id[TUSB320_ID_LEN]);

/* モードを変える 3 回の書き込み（0x0A）。current は今の 0x0A。DEBOUNCE はそのまま残し、I2C_SOFT_RESET は
 * 立てない。writes[0] と writes[1] の間はすぐ、writes[1] と writes[2] の間は TUSB320_TERM_WAIT_MS 待つ */
void tusb320_mode_writes(uint8_t current, tusb320_mode_t mode, tusb320_pref_t pref, uint8_t writes[3]);

/* 0x0A がそのモードと優先で、端子が有効か */
bool tusb320_control_is(uint8_t control, tusb320_mode_t mode, tusb320_pref_t pref);

tusb320_attached_t tusb320_attached(uint8_t status);
const char *tusb320_attached_name(tusb320_attached_t a);

#endif /* SKJAR_TUSB320_H */
