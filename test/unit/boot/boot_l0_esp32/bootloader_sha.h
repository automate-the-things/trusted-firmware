/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Stand-in for ESP-IDF's bootloader_sha.h, for test_boot_l0_esp32_mutate.c
 * alone: the SHA-256 boot/hal/esp32/boot_l0.c's secure boot v2 diagnostic
 * takes over an image's signed span. The test implements it.
 */
#ifndef TFW_TEST_L0_BOOTLOADER_SHA_H
#define TFW_TEST_L0_BOOTLOADER_SHA_H

#include <stddef.h>
#include <stdint.h>

typedef void *bootloader_sha256_handle_t;

bootloader_sha256_handle_t bootloader_sha256_start(void);
void bootloader_sha256_data(bootloader_sha256_handle_t handle, const void *data, size_t data_len);
void bootloader_sha256_finish(bootloader_sha256_handle_t handle, uint8_t *digest);

#endif
