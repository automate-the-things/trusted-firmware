/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw-boot's way to the application on the STM32H5 (#1902), boot/boot_hal.h's
 * tfw_boot_jump_application, in place of boot_jump.c (mk/boot.mk,
 * BOOT_JUMP_SRCS): the part's hide level goes from 1 to 2 before the
 * application's first instruction. From level 2 on the part denies reads of
 * the flash its option bytes name as the hide area (RM0481 Rev 6, 7.6.2).
 * Nothing here sets that area, and the factory's option bytes name none.
 *
 * tfw-boot cannot raise the level and then jump: its own code is in the flash
 * the area is for. So it leaves through JumpHDPLvl2, ST's service in system
 * flash for a part with TrustZone disabled (RM0481 7.7.1), which raises the
 * level, enables an MPU region its caller has defined, loads the stack
 * pointer from the vector table and enters the reset handler. It does not
 * return, unless it refuses what it was given.
 *
 * No part has run this yet. RM0481 and ST's header leave open whether the
 * service needs the MPU on in MPU_CTRL or turns it on itself, so it is on
 * here, with no region enabled and the default map behind it; and what the
 * service does at a level other than 1, so it is not called at one.
 */

#include <stdint.h>
#include <string.h>

#include "tfw/boot.h"
#include "tfw/config.h"
#include "../../../boot_hal.h"
#include "../../../boot_recovery.h"
#include "../boot_soc.h"
#include "stm32h5/soc_regs.h"

/* The region's number: tfw-boot uses no other. */
#define APP_REGION 0u

_Static_assert(TFW_BOOT_APP_BASE % TFW_H5_MPU_GRAIN == 0u &&
               TFW_BOOT_APP_SIZE % TFW_H5_MPU_GRAIN == 0u,
               "an MPU region cannot span the application's region exactly");

/* The application's region, its vector table and reset handler in it, for the
 * service to enable: executable and read-only, and disabled until then.
 *
 * The region stays on while the application runs. hal_mpu.c arms a table of
 * the application's own only on a TFW_CM_MPU board, and this part is not one.
 * The application starts and runs under it because it reads and executes its
 * region and writes nothing there: its pages in flash are outside it
 * (board_profile.h), and an image of this row takes no update. */
static void define_app_region(void)
{
    TFW_H5_MPU_CTRL  = 0u;
    TFW_H5_MPU_MAIR0 = TFW_H5_MPU_MAIR0_NORMAL;
    TFW_H5_MPU_RNR   = APP_REGION;
    TFW_H5_MPU_RBAR  = TFW_BOOT_APP_BASE | TFW_H5_MPU_RBAR_AP_RO;
    TFW_H5_MPU_RLAR  = TFW_BOOT_APP_BASE + TFW_BOOT_APP_SIZE - TFW_H5_MPU_GRAIN;
    TFW_H5_MPU_CTRL  = TFW_H5_MPU_CTRL_ENABLE | TFW_H5_MPU_CTRL_PRIVDEFENA;
    tfw_cm_dsb();
    tfw_cm_isb();
}

__attribute__((noinline)) void tfw_cm_boot_hide_start(void)
{
    TFW_H5_RCC_APB3ENR |= TFW_H5_RCC_APB3ENR_SBSEN;
    (void)TFW_H5_RCC_APB3ENR;   /* the clock is on once this reads back */
    if ((TFW_H5_SBS_HDPLSR & TFW_H5_SBS_HDPLSR_HDPL) != TFW_H5_HDPL_1) {
        return;
    }

    tfw_cm_boot_uart_off();
    define_app_region();
    (void)((tfw_h5_nsslib_jump_t)(uintptr_t)TFW_H5_NSSLIB_JUMP_HDPL2)(TFW_BOOT_APP_BASE,
                                                                     APP_REGION);

    /* Refused: as it was, for the recovery. */
    TFW_H5_MPU_CTRL = 0u;
    tfw_cm_dsb();
    tfw_cm_isb();
    tfw_boot_uart_init(TFW_UART_BAUD);
}

/* The level did not rise, so the application does not start: recovery, as for
 * an image that does not verify, and never the plain jump. The block
 * boot_main.c left for the application holds the CDI, and nobody is to read it
 * now. Recovery gets a blank platform block, as when none loads. */
void tfw_boot_jump_application(void)
{
    static const uint8_t no_handoff[TFW_BOOT_HANDOFF_LEN];
    tfw_boot_platform_t  plat;

    tfw_cm_boot_hide_start();
    tfw_boot_handoff_write(no_handoff, TFW_BOOT_HANDOFF_LEN);
    memset(&plat, 0, sizeof plat);
    tfw_boot_recovery(&plat, TFW_ERR_BAD_STATE);
}
