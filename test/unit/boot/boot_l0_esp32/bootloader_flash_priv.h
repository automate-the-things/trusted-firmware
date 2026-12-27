/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Stand-in for ESP-IDF's bootloader_flash_priv.h, for
 * test_boot_l0_esp32_mutate.c alone: the flash reads and mappings
 * boot/hal/esp32/boot_l0.c's secure boot v2 diagnostic makes. The test
 * implements them.
 */
#ifndef TFW_TEST_L0_BOOTLOADER_FLASH_PRIV_H
#define TFW_TEST_L0_BOOTLOADER_FLASH_PRIV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t   bootloader_flash_read(size_t src_addr, void *dest, size_t size, bool allow_decrypt);
const void *bootloader_mmap(uint32_t src_addr, uint32_t size);
void        bootloader_munmap(const void *mapping);

#endif
