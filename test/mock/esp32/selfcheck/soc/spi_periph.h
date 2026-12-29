/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host stand-in for ESP-IDF v5.5.5's soc/spi_periph.h: the GPIO matrix
 * input signal of each SPI controller's MISO line, the one field
 * src/hal/esp32/hal_selfcheck.c reads. test/unit/test_esp_selfcheck.c
 * defines the table.
 */
#ifndef TFW_MOCK_SELFCHECK_SPI_PERIPH_H
#define TFW_MOCK_SELFCHECK_SPI_PERIPH_H

#include <stdint.h>

#define SOC_SPI_PERIPH_NUM 3

typedef struct {
    const uint8_t spiq_in;
} spi_signal_conn_t;

extern const spi_signal_conn_t spi_periph_signal[SOC_SPI_PERIPH_NUM];

#endif
