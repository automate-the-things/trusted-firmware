/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5's core clock in the Non-secure image TF-M boots (TFM_NS=1),
 * linked in place of hal_clock.c: the clock is the one BL2 leaves, and this
 * image writes no clock, power or wait-state field.
 *
 * BL2 runs HCLK and every bus at 240 MHz from PLL1, in VOS0, with the five
 * wait states that range needs from 210 to 250 MHz (RM0481 Rev 6, Table 48).
 * scripts/tfm-ns-needs.py reads the 240 MHz from the platform's source, as
 * its answer to hclk=240000000.
 *
 * The same table pairs those wait states with a programming delay, FLASH_ACR
 * WRHIGHFREQ, of 2. Nothing in the platform writes that field, so it holds its
 * reset value, 1, until this image sets it. FLASH_ACR has no secure attribute
 * (RM0481 Rev 6, 7.11.1): the field times the Secure side's flash writes as
 * well as this image's, from here on. It is read back, as hal_clock.c reads
 * back LATENCY, so no flash write starts on the old delay.
 */

#include <stdint.h>

#include "tfw/config.h"
#include "soc_regs.h"
#include "h5_calc.h"

/* FLASH_ACR WRHIGHFREQ, bits 5:4. */
#define ACR_WRHIGHFREQ   (0x3u << 4)
#define ACR_WRHIGHFREQ_2 (0x2u << 4)

_Static_assert(TFW_CM_CPU_HZ == 240000000uL,
               "TF-M's BL2 leaves the STM32H5 at 240 MHz: TFW_CM_CPU_HZ must say so");

void tfw_h5_clock_early(void)
{
    TFW_H5_FLASH_ACR = (TFW_H5_FLASH_ACR & ~ACR_WRHIGHFREQ) | ACR_WRHIGHFREQ_2;
    while ((TFW_H5_FLASH_ACR & ACR_WRHIGHFREQ) != ACR_WRHIGHFREQ_2) { }
}
