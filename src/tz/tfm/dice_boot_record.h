/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * What MCUboot (BL2) measured, as TF-M's Measured Boot service returns it to
 * a secure partition (tfm_measured_boot_read_measurement): one slot per
 * image, with the component's name in sw_type and the value. This file checks
 * one slot's answer and takes the value; the call is the partition's.
 *
 * The value is the service's, not the image hash itself: the service extends
 * a slot that starts as zeros, so it is SHA-256(32 zero bytes || image hash).
 * docs/manifest-device-layers/engineering.md, "MCUboot's measurements under
 * TF-M", says what a TF-M build needs for the service to answer.
 */
#ifndef TFW_TZ_TFM_DICE_BOOT_RECORD_H
#define TFW_TZ_TFM_DICE_BOOT_RECORD_H

#include <stddef.h>
#include <stdint.h>
#include "tfw/status.h"

#define TFW_DICE_BOOT_RECORD_VALUE_LEN 32u

/* The names BL2 gives its images (TF-M's boot_measurement_sw_type): image 0,
 * the secure one, and image 1, the non-secure one. */
#define TFW_DICE_BOOT_RECORD_S  "RT_0"
#define TFW_DICE_BOOT_RECORD_NS "RT_1"

/* One slot as the service answered it. sw_type is not NUL-terminated. */
typedef struct {
    const uint8_t *sw_type;
    size_t         sw_type_len;
    const uint8_t *value;
    size_t         value_len;
} tfw_dice_boot_record_t;

/* Copies the slot's value to out when the slot is component's. A slot that
 * names another component or none, or whose value is not a SHA-256, is
 * TFW_ERR_BAD_STATE and out is not written. A slot extended after BL2 wrote
 * it names none: the service clears the name when it extends. An empty
 * component does not ask for such a slot: it is refused too. */
tfw_status_t tfw_dice_boot_record_read(const tfw_dice_boot_record_t *rec, const char *component,
                                       uint8_t out[TFW_DICE_BOOT_RECORD_VALUE_LEN]);

#endif /* TFW_TZ_TFM_DICE_BOOT_RECORD_H */
