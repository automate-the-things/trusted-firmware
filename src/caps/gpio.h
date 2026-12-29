/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_GPIO_H
#define TFW_CAPS_GPIO_H

#include "tfw/hal.h"
#include "tfw/status.h"
#include "../core/reader.h"
#include "../core/writer.h"

tfw_status_t tfw_gpio_cmd_mode(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_gpio_cmd_read(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_gpio_cmd_write(tfw_reader_t *r, tfw_writer_t *w);

/* 1 for a pin this build uses itself: the board's flags say so, or SPI or I2C
 * holds it since its first use (bus.h). */
uint8_t      tfw_gpio_pin_taken(tfw_pin_t pin);

/* The pin's reference, for a command that drives it: the board's answer for a
 * pin it cannot drive, TFW_ERR_RESERVED_PIN for one that is taken. */
tfw_status_t tfw_gpio_resolve(tfw_pin_t pin, tfw_pinref_t *ref);

#endif /* TFW_CAPS_GPIO_H */
