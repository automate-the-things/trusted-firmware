/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_OTA_FLOOR_H
#define TFW_OTA_FLOOR_H

/* The rollback floor OTA_INFO reports (#77): the one tfw-boot enforces. Under
 * a software-tier tfw-boot that is the platform block's copy
 * (ota_floor_eeprom.c); under an element-tier one it is the element's
 * monotonic counter (ota_floor_atecc.c), and the block's copy is stale once an
 * update has advanced the counter. The tier is tfw-boot's, never the
 * application's CRYPTO: on a board that can have either boot mk/firmware.mk
 * links both files, and ota_floor_auto.c picks by the handoff's tier; a board
 * with no element tier links ota_floor_eeprom.c alone. `*out` is written only
 * on TFW_OK; an element that cannot be read is TFW_ERR_CRYPTO, never the
 * block's value. */

#include <stdint.h>
#include "tfw/boot.h"

tfw_status_t tfw_otactl_floor(const tfw_boot_platform_t *p, uint32_t *out);

#endif /* TFW_OTA_FLOOR_H */
