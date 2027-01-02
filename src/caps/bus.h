/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_BUS_H
#define TFW_CAPS_BUS_H
#include "tfw/status.h"
#include "tfw/types.h"
#include "../core/reader.h"
#include "../core/writer.h"

/* Leaves I2C and SPI off, each until its first use -- called once from
 * main.c. Exactly one of this and bus_none.c's stub is linked, so
 * main.c can call it unconditionally regardless of TFW_FEATURE_I2C/SPI/ONEWIRE:
 * see the BUS_SRCS selection in mk/firmware.mk, the same shape CRYPTO_SRCS uses for
 * the crypto tier. */
void        tfw_bus_init(void);

/* Takes SDA and SCL for I2C until reset, and switches I2C on at config.h's
 * TFW_I2C_DEFAULT_HZ, or at TFW_ELEMENT_I2C_HZ when a secure element answered at
 * boot. I2C_XFER calls it before its transfer. TFW_ERR_BUSY, with
 * no pin taken and I2C still off, while a timed hold, PWM or a tone is on one of
 * the two. TFW_OK, and nothing changes, once they are taken, by I2C_CONFIG or
 * I2C_XFER.
 *
 * bus_none.c's stub answers TFW_OK, as it does for SPI. */
tfw_status_t tfw_bus_i2c_take(void);

/* 1 while I2C holds the pin. A command that drives a pin is refused on it
 * (tfw_gpio_resolve), and so is SPI_XFER with it as chip select. Any pin number
 * may be asked about. The stub answers 0.
 *
 * It answers for the host's commands alone: a secure element's driver uses the
 * bus without taking the pins here. */
uint8_t     tfw_bus_i2c_holds(tfw_pin_t pin);

/* Takes MOSI, SCK and SS for SPI until reset, and switches SPI on with
 * config.h's TFW_SPI_DEFAULT_*. A driver on the bus calls it at its start,
 * before it drives any pin, and sets its own mode and clock before each of its
 * transactions; SPI_XFER sets the host's again before its own.
 * TFW_ERR_BUSY, with no pin taken and SPI still off, while a timed hold, PWM
 * or a tone is on one of the three. TFW_OK, and nothing changes, once they are
 * taken, by a driver, SPI_CONFIG or SPI_XFER.
 *
 * bus_none.c's stub answers TFW_OK: with no SPI command in the image, a driver
 * has the bus to itself. */
tfw_status_t tfw_bus_spi_take(void);

/* 1 while SPI holds the pin. A command that drives a pin is refused on it
 * (tfw_gpio_resolve). Any pin number may be asked about. The stub answers 0. */
uint8_t     tfw_bus_spi_holds(tfw_pin_t pin);

/* Non-zero when `addr` belongs to a driver linked into this build, which
 * I2C_XFER then refuses as it does the element's. The OPTIGA Trust M transport
 * (src/crypto/optiga/optiga_i2c.c) defines it for its own address;
 * bus_held_none.c defines it for every build that links no such driver. The
 * object list picks one (mk/firmware.mk's BUS_HELD_SRCS), so a build that links
 * neither fails to link rather than leaving an address open. */
uint8_t     tfw_bus_i2c_held(uint8_t addr);

tfw_status_t tfw_i2c_cmd_xfer(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_i2c_cmd_config(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_spi_cmd_xfer(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_spi_cmd_config(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_ow_cmd_reset(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_ow_cmd_write(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_ow_cmd_read(tfw_reader_t *r, tfw_writer_t *w);
#endif
