/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The half period of a tone, shared by the SoCs whose pin toggles once per
 * match of a counter: mcxn94x, nrf54l, rp2350 and stm32h5. A full wave is two
 * matches, so a match is clk_hz / (2 * hz) counts. Each SoC adds its own
 * prescaler search and the fewest counts its timer can do. The MPS2's
 * (mps2/soc_regs.h) and the i.MX 95's (imx95/gpt.h) cut the fraction off
 * instead of rounding, so they keep their own.
 */
#ifndef TFW_CM_TONE_H
#define TFW_CM_TONE_H

#include <stdint.h>

/* clk_hz / (2 * hz), rounded to nearest with a tie up; 0 for 0 Hz and for a
 * half period under min counts. round(q / 2) of the whole quotient
 * q = clk_hz / hz is the same number, and nothing in it can overflow. */
static inline uint32_t tfw_cm_tone_half(uint32_t clk_hz, uint32_t hz, uint32_t min)
{
    uint32_t q;
    uint32_t half;

    if (hz == 0u) {
        return 0u;
    }
    q    = clk_hz / hz;
    half = q / 2u + (q & 1u);
    return (half < min) ? 0u : half;
}

#endif /* TFW_CM_TONE_H */
