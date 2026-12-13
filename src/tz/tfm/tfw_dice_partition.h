/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The TF-M DICE partition's init inputs (#608 slice 3): see
 * tfw_dice_partition.c. The SFN entry points themselves are declared by the
 * psa_manifest/tfw_dice.h TF-M generates from tfw_dice.yaml.
 */
#ifndef TFW_TZ_TFM_DICE_PARTITION_H
#define TFW_TZ_TFM_DICE_PARTITION_H

#include <stdint.h>
#include "tfw/status.h"

/* The HKDF info the UDS is derived from the HUK under. */
#define TFW_DICE_UDS_INFO     "tfw-dice-uds-v1"
#define TFW_DICE_UDS_INFO_LEN 15u

/* The Measured Boot slot of the non-secure image: RT_1, the second runtime
 * image BL2 measures (slot 2 is RT_0, the secure image). */
#define TFW_DICE_MEASUREMENT_SLOT 3u

/* The UDS from the HUK; TFW_ERR_NOT_PROVISIONED, with uds zeroed, on any
 * crypto refusal. */
tfw_status_t tfw_dice_tfm_uds(uint8_t uds[32]);

/* The non-secure image's measurement; TFW_ERR_NOT_PROVISIONED unless the slot
 * reads, is locked and holds a SHA-256. */
tfw_status_t tfw_dice_tfm_measurement(uint8_t out[32]);

#endif
