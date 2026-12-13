/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host stand-in for the PSA Crypto API 1.1 subset
 * src/tz/tfm/tfw_dice_partition.c uses: key derivation from a key ID.
 * test/unit/test_dice_partition_tfm.c defines the calls. The values are the
 * PSA Crypto API's.
 */
#ifndef TFW_TEST_PSA_CRYPTO_H
#define TFW_TEST_PSA_CRYPTO_H

#include <stdint.h>
#include <stddef.h>
#include "psa/client.h"

typedef uint32_t psa_algorithm_t;
typedef uint32_t psa_key_id_t;
typedef uint16_t psa_key_derivation_step_t;

#define PSA_ERROR_NOT_PERMITTED   ((psa_status_t)-133)
#define PSA_ERROR_DOES_NOT_EXIST  ((psa_status_t)-140)

#define PSA_ALG_SHA_256          ((psa_algorithm_t)0x02000009)
#define PSA_ALG_SHA_512          ((psa_algorithm_t)0x0200000b)
#define PSA_ALG_HKDF(hash_alg)   ((psa_algorithm_t)(0x08000100 | ((hash_alg) & 0x000000ff)))

#define PSA_KEY_DERIVATION_INPUT_SECRET ((psa_key_derivation_step_t)0x0101)
#define PSA_KEY_DERIVATION_INPUT_INFO   ((psa_key_derivation_step_t)0x0203)

typedef struct psa_key_derivation_s {
    psa_algorithm_t alg;
    int             live;
} psa_key_derivation_operation_t;

#define PSA_KEY_DERIVATION_OPERATION_INIT { 0, 0 }

psa_status_t psa_key_derivation_setup(psa_key_derivation_operation_t *op,
                                      psa_algorithm_t alg);
psa_status_t psa_key_derivation_input_key(psa_key_derivation_operation_t *op,
                                          psa_key_derivation_step_t step,
                                          psa_key_id_t key);
psa_status_t psa_key_derivation_input_bytes(psa_key_derivation_operation_t *op,
                                            psa_key_derivation_step_t step,
                                            const uint8_t *data,
                                            size_t data_length);
psa_status_t psa_key_derivation_output_bytes(psa_key_derivation_operation_t *op,
                                             uint8_t *output,
                                             size_t output_length);
psa_status_t psa_key_derivation_abort(psa_key_derivation_operation_t *op);

#endif
