/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5's core clock where this firmware sets it: tfw-boot (mk/boot.mk)
 * and every image TF-M does not boot. The image TF-M boots links
 * hal_clock_tfm.c in its place (mk/firmware.mk).
 *
 * The part leaves reset on the HSI, a 64 MHz RC oscillator, with
 * no AHB or APB prescaler and three flash wait states (ST's
 * stm32h5xx_hal_rcc.c, its "RCC specific features"); the HSI's own divider,
 * HSIDIV, is what ST's SystemInit sets to 1 (system_stm32h5xx.c), so this
 * port does the same rather than trust its reset value. 64 MHz needs three
 * wait states in VOS3, the voltage range of reset, so the wait states are
 * written first and read back, and the divider second, as the order of a
 * clock raise must be. Every bus then runs at TFW_CM_CPU_HZ: SysTick
 * (src/hal/cortex-m/hal_tick.c) and the board's console USART (soc_console.h):
 * the STM32H573I-DK's USART1, whose kernel clock at reset is PCLK2 (RCC_CCIPR1
 * USART1SEL 0), or the NUCLEO-H563ZI's USART3, whose is PCLK1 (USART3SEL 0,
 * TO CONFIRM against RM0481).
 */

#include <stdint.h>

#include "tfw/config.h"
#include "soc_regs.h"
#include "h5_calc.h"

#define HSI_HZ 64000000uL

_Static_assert(TFW_CM_CPU_HZ == HSI_HZ,
               "the STM32H5 runs on the undivided HSI: TFW_CM_CPU_HZ must be 64 MHz");

void tfw_h5_clock_early(void)
{
    uint8_t ws = tfw_h5_flash_ws_vos3((uint32_t)TFW_CM_CPU_HZ);

    TFW_H5_FLASH_ACR = (TFW_H5_FLASH_ACR & ~TFW_H5_FLASH_ACR_LATENCY) | ws;
    while ((TFW_H5_FLASH_ACR & TFW_H5_FLASH_ACR_LATENCY) != ws) { }

    TFW_H5_RCC_CR = TFW_H5_RCC_CR & ~TFW_H5_RCC_CR_HSIDIV;
    while ((TFW_H5_RCC_CR & TFW_H5_RCC_CR_HSIDIVF) == 0u) { }
}
