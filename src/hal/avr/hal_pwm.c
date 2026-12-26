/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <avr/io.h>
#include <util/atomic.h>
#include "tfw/hal.h"
#include "tfw/config.h"

#define REG8(a)  _SFR_MEM8(a)
#define REG16(a) _SFR_MEM16(a)

/* TCCRnB is TCCRnA + 1 on every timer in the boards' PWM tables, so the tables
 * do not carry it. */
#define TCCRB(tccra) REG8((tccra) + 1u)

/* clk/64. Timer2, the one 8-bit PWM timer, has a prescaler of its own; its bit
 * is spelled out because the ATmega32U4 has no Timer2 and no CS22. */
#define CLK64_TIMER2 0x04u
#define CLK64_16BIT  (_BV(CS11) | _BV(CS10))

/*
 * Phase-correct PWM, 8-bit, non-inverting, at F_CPU / (64 * 510).
 *
 * The timer is configured on first use rather than at boot: a board that never
 * calls pwm_write should not have its timers running, both for the power and
 * because a timer left counting is a timer someone else cannot use.
 */
tfw_status_t tfw_hal_pwm_write(const tfw_pwmref_t *p, uint8_t duty)
{
    tfw_status_t st    = TFW_ERR_BUSY;
    uint16_t     tccra = p->tccra;
    uint8_t      clock;

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        /* Bit 1 of TCCRnA is CTC on an 8-bit timer, and a timer in CTC mode
         * has an owner: the tone on Timer2, the tick on Timer0. No 16-bit
         * timer sets it here. */
        if ((REG8(tccra) & _BV(WGM01)) == 0u) {
            if (p->is16) {
                /* A 16-bit OCR must be written as a word, low byte first, or
                 * the high byte latches against a stale low byte and the duty
                 * jumps to something nobody asked for. The compiler does this
                 * correctly for a uint16_t store; writing the halves by hand
                 * is what goes wrong. */
                REG16(p->ocr) = duty;
                clock = CLK64_16BIT;
            } else {
                REG8(p->ocr) = duty;
                clock = CLK64_TIMER2;
            }
            /* WGM(n)0 alone selects phase-correct PWM, 8-bit (mode 1), on both
             * timer families here, and the COM bit connects the pin to the
             * compare output. */
            REG8(tccra) |= (uint8_t)(_BV(p->com_bit) | _BV(WGM00));
            TCCRB(tccra) = clock;
            st = TFW_OK;
        }
    }
    return st;
}

tfw_status_t tfw_hal_pwm_stop(const tfw_pwmref_t *p)
{
    uint16_t tccra = p->tccra;

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        /* Disconnect the pin from the compare unit and leave it a plain GPIO,
         * rather than setting a duty of zero -- which would hold the pin low
         * through the timer and quietly prevent digital_write from working.
         * The clock keeps running: the timer's other pins may be in use. */
        REG8(tccra) = (uint8_t)(REG8(tccra) & (uint8_t)~_BV(p->com_bit));
    }
    return TFW_OK;
}

/* ---------------------------------------------------------------- tone */
