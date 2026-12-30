/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_HAL_AVR_PIN_H
#define TFW_HAL_AVR_PIN_H

#include <avr/io.h>
#include "tfw/hal.h"

/*
 * On every classic AVR the three port registers are consecutive: PINx, then
 * DDRx, then PORTx. One address locates all three, which is what lets the board
 * descriptor store a single number per port and this code work unchanged from
 * an ATtiny to an ATmega2560.
 *
 * _SFR_MEM8 rather than _SFR_IO8 because the address is a runtime value from a
 * table, not a compile-time constant. The low I/O registers are also
 * memory-mapped at io+0x20, so a uniform 16-bit address reaches PORTB on an
 * ATtiny85 and PORTL on a 2560 alike -- which removes what would otherwise be a
 * conditional between narrow-I/O and extended-I/O parts.
 */
#define PIN_REG(port)  _SFR_MEM8(port)
#define DDR_REG(port)  _SFR_MEM8((port) + 1u)
#define PORT_REG(port) _SFR_MEM8((port) + 2u)
#define PIN_MASK(p)    ((uint8_t)(1u << (p)->bit))

/* The level on the wire, 0 or 1. It reads PINx, not PORTx: PORTx is the output
 * latch, and on an input pin it returns the pull-up setting. */
static inline uint8_t pin_level(const tfw_pinref_t *p)
{
    return (uint8_t)((PIN_REG(p->port) & PIN_MASK(p)) != 0u);
}

#endif /* TFW_HAL_AVR_PIN_H */
