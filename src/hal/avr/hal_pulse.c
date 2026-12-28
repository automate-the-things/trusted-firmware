/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <avr/io.h>
#include <util/delay.h>
#include "tfw/hal.h"
#include "tfw/config.h"
#include "hal_pin.h"

/*
 * One pass of spin_while() is PASS_CYCLES: PASS_OWN for the loop's own
 * instructions, counted from the compiled code, and a delay for the rest. That
 * is 1 us at 16 MHz and 2 us at 8 MHz, and every width and timeout here is a
 * number of passes.
 */
#define PASS_CYCLES 16u
#define PASS_OWN    14u
#define PASS_US     (PASS_CYCLES / (F_CPU / 1000000UL))
#define PASS_PAD_US ((double)(PASS_CYCLES - PASS_OWN) / ((double)F_CPU / 1e6))

_Static_assert(PASS_US * (F_CPU / 1000000UL) == PASS_CYCLES,
               "one pass must be a whole number of microseconds");

/* Passes in `us`, rounded up: a timeout is never cut short. */
static int32_t passes(uint32_t us)
{
    return (int32_t)((us + (PASS_US - 1u)) / PASS_US);
}

/*
 * Wait while the pin's bit reads `same`, at most `left` passes. Returns the
 * passes left, below 0 when the pin still read `same` after the last.
 *
 * noipa, so that the loop compiles to the same instructions whatever calls it:
 * PASS_OWN depends on that.
 */
static __attribute__((noipa)) int32_t
spin_while(int32_t left, uint16_t port, uint8_t mask, uint8_t same)
{
    while ((uint8_t)(PIN_REG(port) & mask) == same) {
        if (--left < 0) {
            break;
        }
        _delay_us(PASS_PAD_US);
    }
    return left;
}

/*
 * Busy-measured, and interrupts stay ENABLED throughout.
 *
 * Disabling them would give a cleaner measurement and cost the millisecond tick
 * and every byte arriving on the UART -- a trade that buys precision nobody
 * needs and loses the device's ability to be talked to. The jitter an interrupt
 * introduces is a few microseconds on a signal whose shortest meaningful pulse
 * is twenty-six.
 */
tfw_status_t tfw_hal_pulse_in(const tfw_pinref_t *p, uint8_t level,
                            uint32_t timeout_us, uint32_t *out_us)
{
    const uint8_t  mask  = PIN_MASK(p);
    const uint8_t  on    = level ? mask : 0u;
    const int32_t  limit = passes(timeout_us);
    int32_t        left;

    left = spin_while(limit, p->port, mask, on);      /* a pulse in progress */
    if (left >= 0) {
        left = spin_while(left, p->port, mask, on ^ mask);        /* the edge */
    }
    if (left >= 0) {
        left = spin_while(limit, p->port, mask, on);              /* measure */
    }
    if (left < 0) {
        return TFW_ERR_TIMEOUT;
    }
    *out_us = (uint32_t)(limit - left) * PASS_US;
    return TFW_OK;
}

tfw_status_t tfw_hal_pulse_capture(const tfw_pinref_t *p, uint8_t start_level,
                                 uint16_t *out_us, uint8_t max_edges,
                                 uint32_t timeout_us, uint8_t *out_n)
{
    const uint8_t  mask  = PIN_MASK(p);
    const int32_t  limit = passes(timeout_us);
    uint8_t        same  = start_level ? 0u : mask;
    uint8_t        n     = 0u;

    if (spin_while(limit, p->port, mask, same) < 0) {
        return TFW_ERR_TIMEOUT;             /* never lined up on a first edge */
    }

    while (n < max_edges) {
        int32_t  left;
        uint32_t us;

        same ^= mask;
        left  = spin_while(limit, p->port, mask, same);
        if (left < 0) {
            /* A quiet line ends the capture rather than failing it: the edges
             * already recorded are the message, and a sensor that stops
             * talking after forty bits has said everything it had to say. */
            *out_n = n;
            return n ? TFW_OK : TFW_ERR_TIMEOUT;
        }
        us = (uint32_t)(limit - left) * PASS_US;
        out_us[n++] = (uint16_t)(us > 65535u ? 65535u : us);
    }
    *out_n = n;
    return TFW_OK;
}
