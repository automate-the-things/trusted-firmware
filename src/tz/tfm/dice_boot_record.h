/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The image hashes MCUboot (BL2) recorded, as TF-M's Initial Attestation
 * token carries them. This file reads one token; the call for it is the
 * partition's (dice_partition_tfm.c), and the token never leaves it.
 *
 * The token is COSE_Sign1 (RFC 9052) over a CBOR map. Its claim 2399 holds one
 * map per image, encoded by BL2: the image's name, its hash and the hash's
 * algorithm (RFC 9783, section 4.4.1). The value is the hash itself, the one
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

#endif /* TFW_TZ_TFM_DICE_BOOT_RECORD_H */
