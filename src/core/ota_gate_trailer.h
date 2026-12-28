/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The install gate of a board with no tfw-boot (SPEC row `ota`, #1692): nothing
 * checks a staged image's trailer at the next reset there, so the running
 * firmware checks it, and the SUIT manifest, before it installs the image.
 */
#ifndef TFW_CORE_OTA_GATE_TRAILER_H
#define TFW_CORE_OTA_GATE_TRAILER_H

#include <stdint.h>
#include "tfw/boot.h"
#include "tfw/status.h"

/*
 * raw is the staged trailer (TFW_BOOT_TRAILER_LEN bytes), staged_digest and
 * staged_len the measured staged image, env the SUIT envelope. In order:
 * trailer v1, tfw_suit_gate (the envelope's signature, the binding, digest,
 * size, sequence = image_version and the floor p->rollback_floor), then the
 * trailer's own signature through tfw_crypto_verify_image.
 *
 * Only TFW_OK permits the install: p->ota_state is VERIFIED then and FAILED
 * after any refusal. No other field of p is read or written.
 */
tfw_status_t tfw_ota_gate_trailer(tfw_boot_platform_t *p, const uint8_t *raw,
                                  const uint8_t staged_digest[32], uint32_t staged_len,
                                  const uint8_t *env, uint16_t env_len);

#endif /* TFW_CORE_OTA_GATE_TRAILER_H */
