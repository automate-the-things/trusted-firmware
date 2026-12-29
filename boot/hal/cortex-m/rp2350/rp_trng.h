/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The RP2350's random number generator, for the one secret a part draws for
 * itself (rp_otp_prov.h).
 */
#ifndef TFW_BOOT_RP2350_TRNG_H
#define TFW_BOOT_RP2350_TRNG_H

#include <stdint.h>

#include "tfw/status.h"

/* Fills out with random words. TFW_ERR_CRYPTO when one of the generator's own
 * checks failed, TFW_ERR_TIMEOUT when it did not answer. Either can happen on
 * a sound part, and the call can be made again. out can then hold a part of
 * the draw: the caller clears it on every path. The generator is held in reset
 * when this returns. */
tfw_status_t rp_trng_draw(uint32_t *out, uint32_t words);

#endif /* TFW_BOOT_RP2350_TRNG_H */
