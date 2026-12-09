/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The i.MX 95 port's arithmetic and tables (soc_calc.h). No register is
 * touched here: the M7 image and the host tests link this one file.
 *
 * Only 32-bit division is used, and 64-bit only in products, so the M7 build
 * needs no 64-bit division routine from libgcc.
 */

#include <stdint.h>

#include "soc_calc.h"

/* RGPIO banks GPIO1 to GPIO5: the addresses NXP's i.MX 95 device tree in
 * Linux gives them, confirmed by the board read of 2026-11-14 (the stock
 * image's live device tree, A55 view: gpio@47400000, disabled for Linux,
 * gpio@43810000, gpio@43820000, gpio@43840000, gpio@43850000;
 * docs/multi-arch/imx95-design.md section 9.4.1,
 * docs/development/bench/frdm-imx95.md). */
static const uint32_t gpio_bases[TFW_IMX95_GPIO_PORTS] = {
    0x47400000u,   /* GPIO1, in the AON domain */
    0x43810000u,   /* GPIO2 */
    0x43820000u,   /* GPIO3 */
    0x43840000u,   /* GPIO4 */
    0x43850000u,   /* GPIO5 */
};

uint32_t tfw_imx95_gpio_base(uint8_t port)
{
    if (port >= TFW_IMX95_GPIO_PORTS) {
        return 0u;
    }
    return gpio_bases[port];
}

tfw_status_t tfw_imx95_lpuart_baud(uint32_t clk_hz, uint32_t baud, uint32_t *baud_reg)
{
    uint32_t osr;
    uint32_t best_reg = 0u;
    uint64_t best_e = 0u;               /* |clk - baud * N| of the best */
    uint64_t best_n = 0u;               /* its N = ratio * SBR; 0: none yet */

    if (clk_hz == 0u || baud == 0u) {
        return TFW_ERR_RANGE;
    }
    /* The error is weighed on the real rate clk / N, not a truncated one:
     * with P = baud * N, the clock that would give exactly `baud`, the
     * relative error is |clk - P| / P. Bounds: baud * osr <= 0xFFFFFFFF (the
     * guard below) and SBR <= 8191, so P < 2^45 and e = |clk - P| < 2^45;
     * N <= 32 * 8191 = 262112 < 2^18, so e * N < 2^63; e * 1000 < 2^55 and
     * P * 30 < 2^50. Nothing overflows a uint64_t. */
    for (osr = TFW_IMX95_LPUART_OSR_MIN; osr <= TFW_IMX95_LPUART_OSR_MAX; osr++) {
        uint32_t d, sbr, rem;
        uint64_t n, p, e;

        if (baud > 0xFFFFFFFFu / osr) {
            continue;                   /* the divisor would be below 1 */
        }
        d   = baud * osr;
        sbr = clk_hz / d;
        rem = clk_hz % d;
        if (rem >= d - rem && sbr < TFW_IMX95_LPUART_SBR_MAX) {
            sbr++;                      /* to the nearest, without clk + d/2;
                                         * at the cap, the cap is the nearest
                                         * legal divisor */
        }
        if (sbr > TFW_IMX95_LPUART_SBR_MAX) {
            sbr = TFW_IMX95_LPUART_SBR_MAX; /* past the field, the cap is the
                                             * nearest legal divisor too; the
                                             * 3 % check below still refuses
                                             * one too far off */
        }
        if (sbr == 0u) {
            continue;
        }
        n = (uint64_t)osr * sbr;
        p = (uint64_t)baud * n;
        e = (clk_hz > p) ? (uint64_t)clk_hz - p : p - clk_hz;
        /* e / P against best_e / P_best, baud common to both: e * N_best
         * against best_e * N. <=: of equal errors, the higher ratio. */
        if (best_n == 0u || e * best_n <= best_e * n) {
            best_e   = e;
            best_n   = n;
            best_reg = ((osr - 1u) << TFW_IMX95_LPUART_BAUD_OSR_SHIFT) | sbr;
            if (osr < 8u) {
                best_reg |= TFW_IMX95_LPUART_BAUD_BOTHEDGE;
            }
        }
    }
    if (best_n == 0u ||
        best_e * 1000u > (uint64_t)baud * best_n * TFW_IMX95_LPUART_ERR_PPT_MAX) {
        return TFW_ERR_RANGE;
    }
    *baud_reg = best_reg;
    return TFW_OK;
}
