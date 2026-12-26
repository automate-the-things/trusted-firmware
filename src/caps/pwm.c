/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include "pwm.h"
#include "sched.h"
#include "tfw/board.h"
#include "tfw/config.h"
#include "tfw/hal.h"

/* One bit per pin whose compare unit is connected. A stop is called only for a
 * pin recorded here: on some HALs it drives the pin low and can fail. */
static uint8_t g_on[(TFW_PIN_COUNT / 8u) + 1u];

static uint8_t pin_bit(tfw_pin_t pin) { return (uint8_t)(1u << (pin & 7u)); }

/* Every connect and disconnect goes through here, so the record follows each
 * call the HAL accepts. A duty of zero disconnects rather than setting a duty of
 * zero, which would hold the pin low through the timer and quietly break
 * digital_write on it afterwards. */
static tfw_status_t drive(tfw_pin_t pin, const tfw_pwmref_t *ref, uint8_t duty)
{
    uint8_t      on = (uint8_t)(g_on[pin >> 3] & (uint8_t)~pin_bit(pin));
    tfw_status_t st;

    if (duty != 0u) {
        on |= pin_bit(pin);
        st = tfw_hal_pwm_write(ref, duty);
    } else {
        st = tfw_hal_pwm_stop(ref);
    }
    if (st == TFW_OK) {
        g_on[pin >> 3] = on;
    }
    return st;
}

uint8_t tfw_pwm_holds(tfw_pin_t pin)
{
    return (uint8_t)((g_on[pin >> 3] & pin_bit(pin)) != 0u);
}

tfw_status_t tfw_pwm_release(tfw_pin_t pin)
{
    tfw_pwmref_t ref;
    tfw_status_t st;

    if (!tfw_pwm_holds(pin)) {
        return TFW_OK;
    }
    st = tfw_board_pwm(pin, &ref);
    if (st != TFW_OK) {
        return st;
    }
    return drive(pin, &ref, 0u);
}

tfw_status_t tfw_pwm_cmd_write(tfw_reader_t *r, tfw_writer_t *w)
{
    tfw_pin_t    pin  = tfw_read_u8(r);
    uint8_t     duty = tfw_read_u8(r);
    tfw_pwmref_t ref;
    tfw_pinref_t pref;
    tfw_status_t st;

    (void)w;
    if (tfw_board_pin_flags(pin) & (TFW_PIN_RESERVED | TFW_PIN_IN_USE)) {
        return TFW_ERR_RESERVED_PIN;
    }
    /* TFW_ERR_UNSUPPORTED covers both "this pin has no compare unit" and "its
     * unit belongs to the tick timer". CAPS distinguishes them up front, so a
     * host never has to discover it here. */
    st = tfw_board_pwm(pin, &ref);
    if (st != TFW_OK) {
        return st;
    }
    st = tfw_board_pin(pin, &pref);
    if (st != TFW_OK) {
        return st;
    }
    /* A timed hold or a sounding tone keeps its pin, and nothing on it is
     * touched: a duty of zero would stop the unit and drive the pin as well. */
    if (tfw_sched_holds(pin) || tfw_tone_holds(pin)) {
        return TFW_ERR_BUSY;
    }
    /* The HAL is asked before the pin is touched: a write it refuses leaves the
     * pin's mode as it was. */
    if (duty != 0u) {
        st = drive(pin, &ref, duty);
        if (st != TFW_OK) {
            return st;
        }
    }
    /* The pin must be an output for the compare unit to drive it. Doing this
     * here rather than requiring the host to call pin_mode first removes a
     * step whose omission produces a PWM that silently does nothing. */
    st = tfw_hal_gpio_mode(&pref, TFW_PIN_OUTPUT);
    if (st == TFW_OK) {
        /* Duty 0 disconnects here. A duty above 0 is written again, because the
         * mode call gives the pin to GPIO on the STM32H5, MCXN and RP2350, and
         * their write takes it back. */
        st = drive(pin, &ref, duty);
    }
    if (st != TFW_OK && duty != 0u) {
        /* The first write connected the unit: an error must not leave it
         * driving the pin. */
        (void)drive(pin, &ref, 0u);
    }
    return st;
}
