/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The install gate of a board with no tfw-boot (ota_gate_trailer.h).
 */
#include <stdint.h>
#include "tfw/crypto.h"
#include "boot_image.h"
#include "suit.h"
#include "ota_gate_trailer.h"

tfw_status_t tfw_ota_gate_trailer(tfw_boot_platform_t *p, const uint8_t *raw,
                                  const uint8_t staged_digest[32], uint32_t staged_len,
                                  const uint8_t *env, uint16_t env_len)
{
    tfw_boot_trailer_t tr;
    uint8_t            h[TFW_SHA256_LEN];
    tfw_status_t       st;

    /* Trailer v1 only: the parse refuses another magic, version or a set
     * reserved byte. */
    st = tfw_boot_trailer_parse(raw, &tr);
    if (st != TFW_OK) {
        p->ota_state = TFW_BOOT_OTA_FAILED;
        return st;
    }
    /* It sets p->ota_state. */
    st = tfw_suit_gate(p, &tr, staged_digest, staged_len, env, env_len);
    if (st != TFW_OK) {
        return st;
    }
    /* The trailer's signed span under the image key, as tfw-boot checks it
     * elsewhere. */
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
