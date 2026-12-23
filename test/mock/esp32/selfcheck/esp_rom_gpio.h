/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host stand-in for ESP-IDF v5.5.5's esp_rom_gpio.h, the one call
 * src/hal/esp32/hal_selfcheck.c makes: route a peripheral input signal to
 * the pad it reads. test/unit/test_esp_selfcheck.c models the route of the
 * SPI2 MISO signal.
 */
#ifndef TFW_MOCK_SELFCHECK_ESP_ROM_GPIO_H
#define TFW_MOCK_SELFCHECK_ESP_ROM_GPIO_H

#include <stdbool.h>
#include <stdint.h>

void esp_rom_gpio_connect_in_signal(uint32_t gpio_num, uint32_t signal_idx, bool inv);

#endif
