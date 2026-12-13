/* TUSB320 のレジスタの計算（src/tusb320.c）と、送る行（DRP） */
#include <stdio.h>
#include <string.h>

#include "link.h"
#include "tusb320.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

int main(void)
{
    /* 0x00 から読んだ DEVICE_ID（データシートの表 7：0x07〜0x00 = 00 54 55 53 42 33 32 30） */
    const uint8_t id[8] = {0x30, 0x32, 0x33, 0x42, 0x53, 0x55, 0x54, 0x00};
    CHECK(tusb320_id_ok(id));
    const uint8_t other[8] = {0x30, 0x32, 0x33, 0x42, 0x53, 0x55, 0x54, 0x01};
    CHECK(!tusb320_id_ok(other));
    const uint8_t blank[8] = {0};
    CHECK(!tusb320_id_ok(blank));

    /* 起動したまま（0x0A = 0）から DRP、Try.SNK に */
    uint8_t w[3];
    tusb320_mode_writes(0x00, TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK, w);
    CHECK(w[0] == 0x01);    /* DISABLE_TERM だけ */
    CHECK(w[1] == 0x33);    /* MODE_SELECT 11、SOURCE_PREF 01、DISABLE_TERM 1 */
    CHECK(w[2] == 0x32);    /* DISABLE_TERM を戻す */
    CHECK(tusb320_control_is(w[2], TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK));
    CHECK(!tusb320_control_is(w[1], TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK));   /* 端子を切ったまま */

    /* DRP から UFP に戻す。DEBOUNCE（7:6）は残し、I2C_SOFT_RESET（3）は立てない */
    tusb320_mode_writes(0xB2 | TUSB320_SOFT_RESET, TUSB320_MODE_UFP, TUSB320_PREF_STANDARD, w);
    CHECK(w[0] == 0xB3);    /* 今のモードのまま端子を切る */
    CHECK(w[1] == 0x91);    /* DEBOUNCE 10、MODE_SELECT 01、DISABLE_TERM 1 */
    CHECK(w[2] == 0x90);
    CHECK(tusb320_control_is(w[2], TUSB320_MODE_UFP, TUSB320_PREF_STANDARD));
    CHECK(!tusb320_control_is(w[2], TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK));

    /* リセットされた TUSB320（PORT ピンのまま）は、DRP ではない */
    CHECK(!tusb320_control_is(0x00, TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK));

    /* 0x09 の ATTACHED_STATE */
    CHECK(tusb320_attached(0x00) == TUSB320_ATTACHED_NONE);
    CHECK(tusb320_attached(0x70) == TUSB320_ATTACHED_SRC);   /* 01、CABLE_DIR、INTERRUPT_STATUS */
    CHECK(tusb320_attached(0x80) == TUSB320_ATTACHED_SNK);
    CHECK(tusb320_attached(0xC0) == TUSB320_ATTACHED_ACCESSORY);

    /* RP2040 に送る行（docs/protocol.md の 1.2、1.3） */
    char line[80];
    size_t len = link_format(line, sizeof line, "DRP,1");
    CHECK(len > 0);
    char expected[32];
    snprintf(expected, sizeof expected, "$SK,DRP,1*%02X\n", link_crc8("SK,DRP,1", 8));
    CHECK(strcmp(line, expected) == 0);

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("tusb320: ok\n");
    return 0;
}
