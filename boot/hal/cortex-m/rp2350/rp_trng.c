/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The RP2350's random number generator: see rp_trng.h. The sections named here
 * are [RP-DS] release 8's. */
#include <stdint.h>

#include "core/secure_zero.h"
#include "rp_trng.h"
#include "rp2350/soc_regs.h"

/* System clock cycles between two samples of the oscillator. §12.12.2 gives 20
 * to 25 for acceptable results in about 2 ms, and 100 for slower ones that
 * fail the checks, and the NIST tests, far less often. */
#define SAMPLE_CYCLES 100u

/* Reads of RESET_DONE, as hal_adc.c waits for its block. */
#define RESET_POLLS 10000u

/* Reads of RNG_ISR for one block. A block can take more than 100 times the
 * average (§12.12.4). The average here is four times 2 ms, 1.2 million cycles
 * at 150 MHz, and a turn of the loop is at least 6: a read over the APB is 3
 * (§2.1.4). */
#define BLOCK_POLLS 20000000u

/* Starts the generator from its reset and waits for 192 bits. The reset is
 * part of every block: the boot ROM leaves the checks bypassed (§12.12.4.1),
 * and only a reset ends a failed autocorrelation (table 1375). With it the
 * checks are on and the oscillator has its shortest chain (§12.12.2, table
 * 1376). */
static tfw_status_t draw_block(void)
{
    uint32_t i, isr;

    TFW_RP_SET(TFW_RP_RESETS_RESET) = TFW_RP_RESET_TRNG;
    TFW_RP_CLR(TFW_RP_RESETS_RESET) = TFW_RP_RESET_TRNG;
    for (i = 0u; (TFW_RP_RESETS_DONE & TFW_RP_RESET_TRNG) == 0u; i++) {
        if (i == RESET_POLLS) {
            return TFW_ERR_TIMEOUT;
        }
    }
    TFW_RP_TRNG_SAMPLE_CNT1 = SAMPLE_CYCLES;
    TFW_RP_TRNG_SOURCE_ENABLE = TFW_RP_TRNG_SOURCE_ON;
    for (i = 0u; i < BLOCK_POLLS; i++) {
        isr = TFW_RP_TRNG_ISR;
        if ((isr & TFW_RP_TRNG_ISR_FAILED) != 0u) {
            return TFW_ERR_CRYPTO;
        }
        if ((isr & TFW_RP_TRNG_ISR_VALID) != 0u) {
            return TFW_OK;
        }
    }
    return TFW_ERR_TIMEOUT;
}

tfw_status_t rp_trng_draw(uint32_t *out, uint32_t words)
{
    tfw_status_t st = TFW_OK;
    uint32_t     i;

    for (i = 0u; i < words && st == TFW_OK; i++) {
        if (i % TFW_RP_TRNG_EHR_WORDS == 0u) {
            st = draw_block();
        }
        if (st == TFW_OK) {
            out[i] = TFW_RP_TRNG_EHR(i % TFW_RP_TRNG_EHR_WORDS);
        }
    }
    /* Stops the oscillator and clears what was not read of the last block. */
    TFW_RP_SET(TFW_RP_RESETS_RESET) = TFW_RP_RESET_TRNG;
    if (st != TFW_OK) {
        tfw_secure_zero(out, words * sizeof *out);
    }
    return st;
}
