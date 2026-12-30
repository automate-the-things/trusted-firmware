/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The stager's entry points (src/core/ota_stage.h) over the PSA Firmware
 * Update API, with OTA_ACTIVATE, OTA_CONFIRM and OTA_INFO (src/core/ota_ctl.h),
 * tfw_ota_trial_on (src/core/ota_trial.h) and tfw_update_slots
 * (src/core/update_request.h), for a board whose secure side is TF-M:
 * src/tz/ota_fwu_psa.c defines them in place of src/core/ota_stage.c,
 * src/core/ota_activate.c and src/core/ota_ctl.c. This header holds the size
 * of what the adapter keeps in RAM, and what it needs from the image it is in.
 *
 * The update stream is
 *
 *   [MCUboot-signed image][u16 envelope length][SUIT envelope][padding][trailer v1]
 *
 * and only the image reaches the service. Where the image ends is in the
 * trailer, the last bytes to arrive, so the end of the stream is held until
 * then.
 */
#ifndef TFW_OTA_FWU_PSA_H
#define TFW_OTA_FWU_PSA_H

#include "tfw/boot.h"
#include "tfw/config.h"
#include "tfw/status.h"
#include "../core/suit.h"

/* The most of MCUboot's TLV area, at the end of the image, that is held. */
#define TFW_FWU_TLV_MAX 1024u

/* The tail window: all that can follow the image (the envelope with its length
 * field, less than a page of padding, the trailer) and the image's TLV area. */
#define TFW_FWU_TAIL_MAX \
    (TFW_FWU_TLV_MAX + 2u + TFW_SUIT_ENVELOPE_MAX + TFW_OTA_PAGE_MAX + TFW_BOOT_TRAILER_LEN)

/* The build names TFW_FWU_COUNTER_MAX, the highest value MCUboot's security
 * counter for the component can hold on the part. It has no default: a wrong
 * one lets in an image whose confirm leaves a counter that cannot follow. */

/* The lowest image_version OTA_END and OTA_ACTIVATE accept: the number of the
 * last confirmed image. One that cannot be read is an error, never 0, so that
 * no image passes for want of one. */
tfw_status_t tfw_fwu_floor(uint32_t *out);

/* Defined by the image that links the adapter; a status other than TFW_OK
 * fails the session. */

/* The SHA-256 of the image as it is written. One at a time: hash_begin starts
 * a new one, whatever became of the last. */
tfw_status_t tfw_fwu_hash_begin(void);
tfw_status_t tfw_fwu_hash_add(const uint8_t *p, uint32_t len);
tfw_status_t tfw_fwu_hash_end(uint8_t out[TFW_BOOT_MEASURE_LEN]);

/* And, for OTA_ACTIVATE and OTA_CONFIRM: tfw_crypto_sha256 and
 * tfw_crypto_verify_image (tfw/crypto.h), ES256 under the board's image key,
 * with which the authorizations, the envelope and the trailer are signed; and
 * tfw_boot_cose_alg (boot_verify.h), that algorithm. */

#endif /* TFW_OTA_FWU_PSA_H */
