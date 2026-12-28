/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <string.h>

#include "platform_id.h"
#include "boot_platform.h"
#include "tfw/hal.h"

static uint8_t serial[TFW_BOOT_SERIAL_LEN];

/* Reads the platform block and parses it into plat. TFW_ERR_NOT_PROVISIONED
 * (blank region), TFW_ERR_UNSUPPORTED (a layout version this build does not
 * know) and TFW_ERR_CRC (corrupted) mean the same to both callers, as a failed
 * read does: nothing in the block is trusted, and their output stays zero. */
static tfw_status_t read_block(tfw_boot_platform_t *plat)
{
    uint8_t      raw[TFW_BOOT_EE_BLOCK_LEN];
    tfw_status_t st = tfw_hal_nvm_read(TFW_BOOT_EE_BASE, raw, TFW_BOOT_EE_BLOCK_LEN);

    if (st != TFW_OK) {
        return st;
    }
    return tfw_boot_platform_parse(raw, plat);
}

void tfw_platform_id_init(void)
{
    tfw_boot_platform_t plat;

    memset(serial, 0, sizeof serial);

    if (read_block(&plat) == TFW_OK) {
        memcpy(serial, plat.serial, sizeof serial);
    }
}

const uint8_t *tfw_platform_id_serial(void)
{
    return serial;
}

/* Not cached -- see platform_id.h. Re-reads and re-parses the whole block on
 * every call, as tfw_platform_id_init() does once at boot. */
void tfw_platform_id_operator_pubkey(uint8_t out[TFW_BOOT_OPERATOR_PUBKEY_LEN])
{
    tfw_boot_platform_t plat;

    memset(out, 0, TFW_BOOT_OPERATOR_PUBKEY_LEN);
    if (read_block(&plat) == TFW_OK) {
        memcpy(out, plat.operator_pubkey, TFW_BOOT_OPERATOR_PUBKEY_LEN);
    }
}
