/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of the PSA Initial Attestation client API: only the call
 * src/tz/tfm/dice_boot_record.c makes. The TF-M build includes TF-M's own
 * psa/initial_attestation.h instead of this file. The test defines the call
 * (test/unit/test_dice_boot_record.c).
 */
#ifndef TFW_TEST_MOCK_PSA_INITIAL_ATTESTATION_H
#define TFW_TEST_MOCK_PSA_INITIAL_ATTESTATION_H

#include <stddef.h>
#include <stdint.h>
#include "psa/service.h"

psa_status_t psa_initial_attest_get_token(const uint8_t *auth_challenge, size_t challenge_size,
                                          uint8_t *token_buf, size_t token_buf_size,
                                          size_t *token_size);

#endif /* TFW_TEST_MOCK_PSA_INITIAL_ATTESTATION_H */
