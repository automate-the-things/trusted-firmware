/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Stand-in for ESP-IDF's esp_secure_boot.h, for test_boot_l0_esp32_mutate.c
 * alone: the secure boot v2 signature check boot/hal/esp32/boot_l0.c runs
 * when an app fails verification, under its ESP-IDF v5.5 name
 * (components/bootloader_support/include/esp_secure_boot.h). The test
 * implements it.
 */
#ifndef TFW_TEST_L0_ESP_SECURE_BOOT_H
#define TFW_TEST_L0_ESP_SECURE_BOOT_H

#include <stdint.h>

#include "esp_err.h"

/* The secure boot v2 signature sector: ESP-IDF's is a 4 KiB flash sector. */
typedef struct {
    uint8_t sector[4096];
} ets_secure_boot_signature_t;

esp_err_t esp_secure_boot_verify_sbv2_signature_block(const ets_secure_boot_signature_t *sig_block,
                                                      const uint8_t *image_digest,
                                                      uint8_t *verified_digest);

#endif
