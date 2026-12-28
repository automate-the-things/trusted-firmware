/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The i.MX 95 M7's install-time OTA gate (#1440 slice 11; docs/plans/1440.md
 * O6, O7 and O10, each (a) by owner ruling 1881 TF-1). With no tfw-boot on
 * the board, the trailer's signature tfw-boot would check at the next reset
 * is checked here, in the running firmware, before OTA_ACTIVATE.
 *
 * This file holds the trailer to the board; ota_gate_trailer.c is the rest.
 */
#include <stdint.h>
#include "tfw/config.h"
#include "boot_image.h"
#include "ota_gate_imx95.h"
#include "ota_gate_trailer.h"

/* tfw_suit_gate binds the trailer to TFW_BOARD_ID: on the board that is 0x41. */
_Static_assert(TFW_BOARD_ID == TFW_IMX95_OTA_BOARD_ID,
               "the i.MX 95 OTA gate builds only where TFW_BOARD_ID is 0x41");

tfw_status_t tfw_imx95_ota_gate(tfw_boot_platform_t *p, const uint8_t *raw,
                                const uint8_t staged_digest[32], uint32_t staged_len,
                                const uint8_t *env, uint16_t env_len)
{
    tfw_boot_trailer_t tr;
    tfw_status_t       st;

    st = tfw_boot_trailer_parse(raw, &tr);
    if (st == TFW_OK && tr.board_id != TFW_IMX95_OTA_BOARD_ID) {
        st = TFW_ERR_UNSUPPORTED;
    }
    if (st != TFW_OK) {
        p->ota_state = TFW_BOOT_OTA_FAILED;
        return st;
    }
    /* p->rollback_floor is the software floor (O10 (a): the floor store, no
     * fuse version); the image key is pinned in the AHAB-signed platform
     * block (O7 (a)). */
    return tfw_ota_gate_trailer(p, raw, staged_digest, staged_len, env, env_len);
}
