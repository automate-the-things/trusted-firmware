/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5's random words in the Non-secure image TF-M boots (TFM_NS=1),
 * linked in place of hal_rng.c. TF-M keeps the RNG for the Secure side, so a
 * word is drawn from its crypto service through the PSA Crypto API, and this
 * image names no RNG or RCC register.
 */

#include <stddef.h>
#include <stdint.h>

#include "hal_rng.h"
#include "psa/crypto.h"

/* No registers: the callers pass it, and neither call below reads it. */
tfw_h5_rng_t tfw_h5_rng = { NULL, NULL, NULL };

int tfw_h5_rng_init(const tfw_h5_rng_t *r)
{
    (void)r;
    return psa_crypto_init() == PSA_SUCCESS ? 0 : -1;
}

/* The service may have written part of its answer before it refused, so the
 * caller's word is set only from a whole one. */
int tfw_h5_rng_read(const tfw_h5_rng_t *r, uint32_t *out)
{
    uint32_t w = 0;

    (void)r;
    if (psa_generate_random((uint8_t *)&w, sizeof w) != PSA_SUCCESS) {
        return -1;
    }
    *out = w;
    return 0;
}
