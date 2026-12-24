/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host stand-in for ESP-IDF v5.5.5's hal/spi_types.h: the SPI host
 * numbers, of which src/hal/esp32/hal_selfcheck.c names SPI2_HOST.
 */
#ifndef TFW_MOCK_SELFCHECK_SPI_TYPES_H
#define TFW_MOCK_SELFCHECK_SPI_TYPES_H

typedef enum {
    SPI1_HOST = 0,
    SPI2_HOST = 1,
    SPI3_HOST = 2,
} spi_host_device_t;

#endif
