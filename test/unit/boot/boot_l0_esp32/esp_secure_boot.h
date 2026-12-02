/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Stand-in for ESP-IDF's esp_secure_boot.h, for test_boot_l0_esp32_mutate.c
 * alone: the secure boot v2 signature check boot/hal/esp32/boot_l0.c runs
 * when an app fails verification. The test implements it.
 */
#ifndef TFW_TEST_L0_ESP_SECURE_BOOT_H
#define TFW_TEST_L0_ESP_SECURE_BOOT_H

#include <stdint.h>

#include "esp_err.h"

esp_err_t esp_secure_boot_verify_signature(uint32_t src_addr, uint32_t length);

#endif
