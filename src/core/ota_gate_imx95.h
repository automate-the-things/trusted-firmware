/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The i.MX 95 M7's install-time OTA gate (SPEC row `imx95`, #1440 slice 11).
 *
 * The board has no tfw-boot (docs/plans/1440.md O6 (a), AHAB alone): the
 * ROM and the System Manager start the M7, so nothing checks a staged
 * image's trailer at the next reset. The running firmware checks it here,
 * before OTA_ACTIVATE writes anything.
 */
#ifndef TFW_CORE_OTA_GATE_IMX95_H
#define TFW_CORE_OTA_GATE_IMX95_H

#include <stdint.h>
#include "tfw/boot.h"
#include "tfw/status.h"

/* The board id a trailer v1 names the FRDM-IMX95 M7 by (board_profile.h). */
#define TFW_IMX95_OTA_BOARD_ID 0x41u

/*
 * raw is the staged trailer (TFW_BOOT_TRAILER_LEN bytes), staged_digest and
 * staged_len the measured staged image, env the SUIT envelope. In order:
 * trailer v1, board id 0x41, tfw_suit_gate (the binding, digest, size,
 * sequence = image_version, the software floor p->rollback_floor (O10 (a),
 * no fuse) and the envelope's signature), then the trailer's own signature
 * through tfw_crypto_verify_image under the pinned image key (O7 (a)).
 * TFW_OK alone authorises OTA_ACTIVATE: p->ota_state is VERIFIED then and
 * FAILED after any refusal.
 */
tfw_status_t tfw_imx95_ota_gate(tfw_boot_platform_t *p, const uint8_t *raw,
                                const uint8_t staged_digest[32], uint32_t staged_len,
                                const uint8_t *env, uint16_t env_len);

#endif
