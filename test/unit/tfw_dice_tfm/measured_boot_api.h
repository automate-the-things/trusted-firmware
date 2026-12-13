/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host stand-in for tf-m-extras' partitions/measured_boot/interface/
 * include/measured_boot_api.h: the one read src/tz/tfm/tfw_dice_partition.c
 * makes. test/unit/test_dice_partition_tfm.c defines it.
 */
#ifndef TFW_TEST_MEASURED_BOOT_API_H
#define TFW_TEST_MEASURED_BOOT_API_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "psa/client.h"

psa_status_t tfm_measured_boot_read_measurement(
    uint8_t index, uint8_t *signer_id, size_t signer_id_size,
    size_t *signer_id_len, uint8_t *version, size_t version_size,
    size_t *version_len, uint32_t *measurement_algo, uint8_t *sw_type,
    size_t sw_type_size, size_t *sw_type_len, uint8_t *measurement_value,
    size_t measurement_value_size, size_t *measurement_value_len,
    bool *is_locked);

#endif
