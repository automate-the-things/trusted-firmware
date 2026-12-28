/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* One slot of TF-M's Measured Boot service, checked: dice_boot_record.h. */
#include <string.h>
#include "dice_boot_record.h"

tfw_status_t tfw_dice_boot_record_read(const tfw_dice_boot_record_t *rec, const char *component,
                                       uint8_t out[TFW_DICE_BOOT_RECORD_VALUE_LEN])
{
    if (rec->sw_type_len == 0 || rec->sw_type_len != strlen(component) ||
        memcmp(rec->sw_type, component, rec->sw_type_len) != 0) {
        return TFW_ERR_BAD_STATE;
    }
    if (rec->value_len != TFW_DICE_BOOT_RECORD_VALUE_LEN) {
        return TFW_ERR_BAD_STATE;
    }
    memcpy(out, rec->value, TFW_DICE_BOOT_RECORD_VALUE_LEN);
    return TFW_OK;
}
