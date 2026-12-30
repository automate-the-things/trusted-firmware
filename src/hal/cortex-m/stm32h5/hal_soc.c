/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5's half of what both images share (src/hal/cortex-m/
 * hal_early.h): the independent watchdog, and the early hook that pets it and
 * then sets the clock. tfw-boot links this file as well (mk/boot.mk), so the
 * watchdog's arm and pet exist once.
 *
 * The clock is hal_clock.c's, or hal_clock_tfm.c's in the image TF-M boots.
 *
 * The watchdog. The IWDG counts the LSI, 32 kHz typical (ST's
 * stm32h5xx_hal_conf_template.h, LSI_VALUE), down from its reload and
 * resets the system at zero; a pet reloads it. Unlike mps2-tz's, it cannot be
 * stopped once started: tfw_cm_soc_early pets it instead of disarming it, so
 * an image entered while one runs -- the application after tfw-boot armed the
 * trial's -- has a whole period from its reset handler. The period is 4 s,
 * AVR's longest, which the trial's deadline is written against
 * (boot/boot_hal.h); the LSI's spread moves it, which RM0481 states and this
 * port has not read.
 */

#include <stdint.h>

#include "tfw/config.h"
#include "hal_early.h"
#include "soc_regs.h"
#include "h5_calc.h"
#include "soc_reset.h"

#define LSI_HZ        32000uL
#define WDOG_PERIOD_S 4uL

void tfw_cm_soc_early(void)
{
    TFW_H5_IWDG_KR = TFW_H5_IWDG_KEY_RELOAD;
    tfw_h5_clock_early();
}

void tfw_cm_soc_watchdog_arm(void)
{
    uint8_t  pr = 0u;
    uint16_t rl = 0u;

    (void)tfw_h5_iwdg_timing(LSI_HZ, WDOG_PERIOD_S, &pr, &rl);
    tfw_cm_reset_mark = TFW_CM_MARK_WATCHDOG;
    TFW_H5_IWDG_KR    = TFW_H5_IWDG_KEY_ENABLE;
    TFW_H5_IWDG_KR    = TFW_H5_IWDG_KEY_ACCESS;
    TFW_H5_IWDG_PR    = pr;
    TFW_H5_IWDG_RLR   = rl;
    while ((TFW_H5_IWDG_SR & TFW_H5_IWDG_SR_BUSY) != 0u) { }
    TFW_H5_IWDG_KR    = TFW_H5_IWDG_KEY_RELOAD;
}

void tfw_cm_soc_watchdog_pet(void)
{
    TFW_H5_IWDG_KR = TFW_H5_IWDG_KEY_RELOAD;
}

/* RCC_RSR, decoded and cleared by soc_reset.c. */
tfw_reset_cause_t tfw_cm_soc_reset_cause(uint32_t mark)
{
    return tfw_h5_reset_take(&TFW_H5_RCC_RSR, mark == TFW_CM_MARK_RESETREQ ? 1u : 0u);
}
