#include "tusb320.h"

#include <string.h>

bool tusb320_id_ok(const uint8_t id[TUSB320_ID_LEN])
{
    static const uint8_t expected[TUSB320_ID_LEN] = {'0', '2', '3', 'B', 'S', 'U', 'T', 0};
    return memcmp(id, expected, TUSB320_ID_LEN) == 0;
}

void tusb320_mode_writes(uint8_t current, tusb320_mode_t mode, tusb320_pref_t pref, uint8_t writes[3])
{
    uint8_t keep = (uint8_t)(current & ~TUSB320_SOFT_RESET);
    uint8_t target = (uint8_t)((keep & ~(TUSB320_MODE_MASK | TUSB320_PREF_MASK | TUSB320_DISABLE_TERM)) |
                               (((unsigned)mode << TUSB320_MODE_SHIFT) & TUSB320_MODE_MASK) |
                               (((unsigned)pref << TUSB320_PREF_SHIFT) & TUSB320_PREF_MASK));
    writes[0] = (uint8_t)(keep | TUSB320_DISABLE_TERM);     /* 端子を切って、状態機械を Disabled に */
    writes[1] = (uint8_t)(target | TUSB320_DISABLE_TERM);   /* 端子を切ったまま、モードを変える */
    writes[2] = target;                                     /* 5 ms 後に端子を戻す */
}

bool tusb320_control_is(uint8_t control, tusb320_mode_t mode, tusb320_pref_t pref)
{
    return ((control & TUSB320_MODE_MASK) >> TUSB320_MODE_SHIFT) == (unsigned)mode &&
           ((control & TUSB320_PREF_MASK) >> TUSB320_PREF_SHIFT) == (unsigned)pref &&
           !(control & TUSB320_DISABLE_TERM);
}

tusb320_attached_t tusb320_attached(uint8_t status)
{
    return (tusb320_attached_t)(status >> 6);
}

const char *tusb320_attached_name(tusb320_attached_t a)
{
    switch (a) {
    case TUSB320_ATTACHED_NONE: return "nothing attached";
    case TUSB320_ATTACHED_SRC: return "a device attached (CM0 is the USB host)";
    case TUSB320_ATTACHED_SNK: return "a PC or charger attached (CM0 is a USB device)";
    case TUSB320_ATTACHED_ACCESSORY: return "an accessory attached";
    }
    return "?";
}
