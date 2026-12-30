/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <util/atomic.h>

#include "tfw/hal.h"
#include "hal_pin.h"

/*
 * Every write below is read-modify-write on a shared register, so it must be
 * atomic. Two pins on the same port are two bits of one byte: an interrupt
 * landing between the read and the write loses whatever the ISR changed.
 *
 * The compiler turns a constant bit on a low-I/O port into a single sbi/cbi,
 * which is already atomic and the guard costs nothing. It cannot do that for a
 * runtime bit index, and this firmware resolves pins from a table -- so the
 * guard is doing real work here rather than being defensive decoration.
 */
tfw_status_t tfw_hal_gpio_mode(const tfw_pinref_t *p, tfw_pin_mode_t mode)
{
    uint8_t mask = PIN_MASK(p);

    switch (mode) {
    case TFW_PIN_OUTPUT:
        ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
            DDR_REG(p->port) |= mask;
        }
        return TFW_OK;

    case TFW_PIN_INPUT:
        ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
            DDR_REG(p->port)  = (uint8_t)(DDR_REG(p->port)  & (uint8_t)~mask);
            PORT_REG(p->port) = (uint8_t)(PORT_REG(p->port) & (uint8_t)~mask);  /* pull-up off */
        }
        return TFW_OK;

    case TFW_PIN_INPUT_PULLUP:
        ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
            DDR_REG(p->port)   = (uint8_t)(DDR_REG(p->port) & (uint8_t)~mask);
            PORT_REG(p->port) |= mask;
        }
        return TFW_OK;

    default:
        return TFW_ERR_RANGE;
    }
}

tfw_status_t tfw_hal_gpio_write(const tfw_pinref_t *p, uint8_t level)
{
    uint8_t mask = PIN_MASK(p);

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if (level) {
            PORT_REG(p->port) |= mask;
        } else {
            PORT_REG(p->port) = (uint8_t)(PORT_REG(p->port) & (uint8_t)~mask);
        }
    }
    return TFW_OK;
}

tfw_status_t tfw_hal_gpio_read(const tfw_pinref_t *p, uint8_t *out)
{
    *out = pin_level(p);
    return TFW_OK;
}
