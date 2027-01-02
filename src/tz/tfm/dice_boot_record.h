/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The image hashes MCUboot (BL2) recorded, as TF-M's Initial Attestation
 * token carries them. The partition asks for one token, reads the hashes and
 * clears it: the token never leaves the partition.
 *
 * The token is COSE_Sign1 (RFC 9052) over a CBOR map. Its claim -75006, the
 * software components in TF-M's default token profile (PSA_IOT_1), holds one
 * map per image, encoded by BL2: the image's name, its hash and the hash's
 * algorithm, under the labels of RFC 9783, section 4.4.1. The value is the hash itself, the one
 * the signed image carries in IMAGE_TLV_SHA256. The signature is not checked:
 * the secure partition manager hands the answer over, and the key is the
 * device's own. docs/manifest-device-layers/engineering.md, "MCUboot's
 * measurements under TF-M", has the rules.
 */
#ifndef TFW_TZ_TFM_DICE_BOOT_RECORD_H
#define TFW_TZ_TFM_DICE_BOOT_RECORD_H

#include <stddef.h>
#include <stdint.h>
#include "tfw/status.h"

#define TFW_DICE_BOOT_RECORD_VALUE_LEN 32u

/* measurement-type: the names BL2 gives the secure and the non-secure image. */
#define TFW_DICE_BOOT_RECORD_S  "SPE"
#define TFW_DICE_BOOT_RECORD_NS "NSPE"
/* measurement-desc: BL2's name for SHA-256. */
#define TFW_DICE_BOOT_RECORD_ALG "SHA256"

typedef struct {
    uint8_t secure[TFW_DICE_BOOT_RECORD_VALUE_LEN];
    uint8_t non_secure[TFW_DICE_BOOT_RECORD_VALUE_LEN];
} tfw_dice_boot_record_t;

/* Reads both images' hashes from the len bytes at token. The claims may stand
 * in any order, and one that is not needed is skipped, as is a component of
 * another name.
 *
 * TFW_ERR_BAD_STATE, with both hashes zero, for a token that is truncated,
 * has a byte more, or is not in the shape above; for either image missing or
 * named twice; and for a component whose algorithm or length is not
 * SHA-256's. */
tfw_status_t tfw_dice_boot_record_read(const uint8_t *token, size_t len, tfw_dice_boot_record_t *out);

/* Both running images' hashes, from one token asked of the attestation service
 * over a fixed challenge. TFW_ERR_BAD_STATE, with both hashes zero, which
 * match no image, when the service gives no token or the reader refuses it.
 * The token is cleared on every path. */
tfw_status_t tfw_dice_boot_record_hashes(tfw_dice_boot_record_t *out);

#endif /* TFW_TZ_TFM_DICE_BOOT_RECORD_H */
