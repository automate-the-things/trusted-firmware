/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * ST STM32H573I-DK Discovery kit (#14, docs/boards/stm32h573i-dk.md): the
 * generic Cortex-M port on an STM32H573IIK3Q.
 *
 * The pins are the kit's four user LEDs, the Arduino header's D6 and D5,
 * the PWM pins (TIM5, src/hal/cortex-m/stm32h5/hal_pwm.c; built and
 * host-tested, not yet run on the board), and its six analog inputs, on ADC1
 * (src/hal/cortex-m/stm32h5/hal_adc.c). The kit's buses, Ethernet and secure
 * element are not driven yet, so every other capability is off by file
 * selection, as on mps2-an505.
 *
 * The board id 0x43 is allocated in docs/boards/board-id-registry.md.
 */
#ifndef TFW_BOARD_STM32H573I_DK_H
#define TFW_BOARD_STM32H573I_DK_H

#define TFW_BOARD_NAME "stm32h573i-dk"
#define TFW_BOARD_ID   0x43u   /* docs/boards/board-id-registry.md */
#define TFW_HWMODEL_BOARD 0x000Eu  /* go-xkms EAT profile section 3: hwmodel's board number */

#define TFW_PIN_COUNT  13u
#define TFW_PORT_COUNT 5u      /* GPIOF, GPIOI (LEDs), GPIOH (D5/D6), GPIOA, GPIOB */
#define TFW_PWM_COUNT  2u
/* TFW_ADC_COUNT is the HAL's range-check bound, one past the highest ADC1
 * input a pin uses: A3 is INP19. */
#define TFW_ADC_COUNT  20u
/* tfw-boot's span (TFW_BOOT_EE_LEN, include/tfw/boot.h, 0x140) and the user
 * sector after it, TFW_CM_USER_EE_SIZE below (hal_eeprom.c asserts the sum). */
#define TFW_EEPROM_SIZE 0x2140u

#define TFW_FEATURE_ANALOG  1
#define TFW_FEATURE_PWM     1
#define TFW_FEATURE_TONE    1
/* Tone is TIM3 channel 2 toggling the Arduino header's D3, PB5
 * (src/hal/cortex-m/stm32h5/hal_tone.c; built and host-tested, not yet run
 * on the board). */
#define TFW_TONE_PIN   12u
/* src/hal/cortex-m/hal_pulse.c: the pin through tfw_hal_gpio_read, the time
 * on SysTick, which counts the processor clock, TFW_CM_CPU_HZ. */
#define TFW_FEATURE_PULSE   1
#define TFW_FEATURE_EEPROM  1
/* I2C4 on PB8/PB9 (src/hal/cortex-m/stm32h5/hal_bus.c), on only in the I2C=1
 * row (profile.mk): built and host-tested against a register model, not yet
 * run on the kit. */
/* The Ethernet PHY probe (src/hal/cortex-m/stm32h5/hal_eth_mdio.c, #579): one
 * console line at boot naming the PHY on MDIO and its link, only in the
 * ETH_PROBE=1 build (TFW_CM_ETH_PROBE from profile.mk). */
#if defined(TFW_CM_ETH_PROBE)
#define TFW_H5_ETH_PROBE    1
#else
#define TFW_H5_ETH_PROBE    0
#endif

#if defined(TFW_CM_I2C)
#define TFW_FEATURE_I2C     1
#else
#define TFW_FEATURE_I2C     0
#endif
#define TFW_FEATURE_SPI     0
#define TFW_FEATURE_ONEWIRE 0

/* The soft root: the UDS in tfw-boot's region, the CDI handed over in SRAM,
 * HMAC evidence (src/crypto/soft/). */
#define TFW_FEATURE_ATTEST 1

/* The system clock, which every bus runs at: SysTick, the timers and the
 * USART, MDIO and ADC divisors count it. The HSI undivided, 64 MHz, which
 * src/hal/cortex-m/stm32h5/hal_clock.c sets.
 *
 * Under TF-M (TFM_NS=1, profile.mk) the 240 MHz PLL1 clock TF-M's BL2 leaves,
 * which the image does not change (hal_clock_tfm.c). Each file asserts the
 * clock it is written for. */
#if defined(TFW_H5_TFM_NS)
#define TFW_CM_CPU_HZ 240000000uL
#else
#define TFW_CM_CPU_HZ 64000000uL
#endif

/* Flash geometry for tfw-boot, as addresses: the regions are not offsets from
 * zero, so TFW_FLASH_TOTAL is the end of the flash both sit in
 * (include/tfw/boot.h asserts they fit below it and do not overlap). The
 * application region is the code budget, FLASH_BUDGET in profile.mk.
 *
 * Under TF-M (TFM_NS=1, profile.mk) TF-M's BL2 boots the image from its
 * non-secure primary slot, and the application region starts at the slot's
 * code, TF-M's NS_CODE_START, which make tfm-ns-image reads from the TF-M
 * build and profile.mk passes in with the code region's size. TF-M v2.3.1,
 * platform/ext/target/stm/stm32h573i_dk/include/flash_layout.h: the primary
 * slot at flash offset 0x88000, FLASH_NS_PARTITION_SIZE 0x90000, BL2's
 * 0x400-byte header first, so 0x08088400 on the non-secure flash alias.
 * tfw-boot does not run there; its region keeps its address. */
#define TFW_BOOT_REGION_BASE  0x08000000uL
#define TFW_BOOT_REGION_SIZE  0x00008000uL   /* 32 KiB, BOOT_SECTION */
#if defined(TFW_H5_TFM_NS)
#if !defined(TFW_H5_TFM_NS_CODE_START) || !defined(TFW_H5_TFM_NS_CODE_SIZE)
#error "TFW_H5_TFM_NS needs TFW_H5_TFM_NS_CODE_START and TFW_H5_TFM_NS_CODE_SIZE (profile.mk, from make tfm-ns-image)"
#endif
#define TFW_APP_REGION_BASE   TFW_H5_TFM_NS_CODE_START
#else
#define TFW_APP_REGION_BASE   0x08008000uL
#endif
#define TFW_APP_REGION_SIZE   0x00020000uL   /* 128 KiB, FLASH_BUDGET */
#define TFW_FLASH_TOTAL       0x08200000uL   /* the end of bank 2 */

#if defined(TFW_H5_TFM_NS)
_Static_assert(TFW_APP_REGION_SIZE <= TFW_H5_TFM_NS_CODE_SIZE,
               "the application region does not fit TF-M's non-secure code region");
#endif

/* The platform block, the 192 bytes the AVR keeps in EEPROM
 * (include/tfw/boot.h): bank 1's last 8 KiB sector, one erase unit of its
 * own, which tfw-boot writes and the application reads.
 *
 * Under TF-M (TFM_NS=1) that sector is inside TF-M's non-secure primary slot
 * (0x08088000 to 0x08117FFF), which BL2 swaps on an update, so the block
 * moves to the sector below the user EEPROM, in the 32 KiB flash_layout.h
 * names "Non-secure free data" (flash offset 0x1F8000 to the end of bank 2).
 * tfw-boot does not run there, so nothing programs the block: the
 * application reads it erased. */
#if defined(TFW_H5_TFM_NS)
#define TFW_CM_PLATFORM_BASE  0x081FC000uL
#else
#define TFW_CM_PLATFORM_BASE  0x080FE000uL
#endif
#define TFW_CM_PLATFORM_SIZE  0x00002000uL

/* The application's own EEPROM: bank 2's last 8 KiB sector (sector 127 of
 * bank 2), one erase unit of its own, so a write to it never erases tfw-boot's
 * sector (src/hal/cortex-m/stm32h5/hal_eeprom.c). It is in the bank the code
 * does not run from: the H5 reads one bank while it erases or programs the
 * other, so the application keeps fetching from bank 1 through the erase and
 * SysTick's interrupt keeps counting time. A sector in bank 1 would stall
 * every fetch for the erase, and the ticks of the stall would be lost.
 * The sector is TFW_H5_FLASH_SECTOR (stm32h5xx_hal_flash_ex.h's
 * FLASH_SECTOR_SIZE, src/hal/cortex-m/stm32h5/soc_regs.h). No slot, budget or
 * record of profile.mk reaches it: the application slot ends at 0x08028000,
 * and the linker script (mk/arch/cortex-m/image.ld) places nothing outside
 * the slot. */
#define TFW_CM_USER_EE_BASE   (TFW_FLASH_TOTAL - TFW_CM_USER_EE_SIZE)
#define TFW_CM_USER_EE_SIZE   0x00002000uL

_Static_assert(TFW_CM_USER_EE_BASE >= 0x08100000uL,
               "the user EEPROM sector is not in bank 2, the bank the code does not run from");
_Static_assert(TFW_CM_USER_EE_BASE >= TFW_APP_REGION_BASE + TFW_APP_REGION_SIZE,
               "the user EEPROM sector overlaps the application slot");

/* Board sizing deviations from config.h: none. */

#endif /* TFW_BOARD_STM32H573I_DK_H */
