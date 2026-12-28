/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The i.MX 95 M7's install-time OTA gate (#1440 slice 11; docs/plans/1440.md
 * O6, O7 and O10, each (a) by owner ruling 1881 TF-1). With no tfw-boot on
 * the board, the trailer's signature tfw-boot would check at the next reset
 * is checked here, in the running firmware, before OTA_ACTIVATE.
 */
#include <stdint.h>
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "boot_image.h"
#include "suit.h"
#include "ota_gate_imx95.h"

/* tfw_suit_gate binds the trailer to TFW_BOARD_ID: on the board that is 0x41. */
_Static_assert(TFW_BOARD_ID == TFW_IMX95_OTA_BOARD_ID,
               "the i.MX 95 OTA gate builds only where TFW_BOARD_ID is 0x41");

tfw_status_t tfw_imx95_ota_gate(tfw_boot_platform_t *p, const uint8_t *raw,
                                const uint8_t staged_digest[32], uint32_t staged_len,
                                const uint8_t *env, uint16_t env_len)
{
    tfw_boot_trailer_t tr;
    uint8_t            h[TFW_SHA256_LEN];
    tfw_status_t       st;

    /* Trailer v1 only: the parse refuses another magic, version or a set
     * reserved byte. */
    st = tfw_boot_trailer_parse(raw, &tr);
    if (st == TFW_OK && tr.board_id != TFW_IMX95_OTA_BOARD_ID) {
        st = TFW_ERR_UNSUPPORTED;
    }
    if (st != TFW_OK) {
        p->ota_state = TFW_BOOT_OTA_FAILED;
        return st;
    }
    /* The binding, digest, size, sequence and the software floor in
     * p->rollback_floor (O10 (a): the floor store, no fuse version); it sets
     * p->ota_state. */
    st = tfw_suit_gate(p, &tr, staged_digest, staged_len, env, env_len);
    if (st != TFW_OK) {
        return st;
    }
    /* The trailer's signed span under the image key pinned in the
     * AHAB-signed platform block (O7 (a)), as tfw-boot checks it elsewhere. */
    st = tfw_crypto_sha256(raw, (uint16_t)TFW_BOOT_TR_SIGNED_LEN, h);
    if (st == TFW_OK) {
        st = tfw_crypto_verify_image(h, &raw[TFW_BOOT_TR_SIGNATURE]);
    }
    if (st != TFW_OK) {
        p->ota_state = TFW_BOOT_OTA_FAILED;
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}
