/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Tone, in its own translation unit.
 *
 * Not because it is large, but because it is OPTIONAL and the rule in this tree
 * is that a feature is gated by including or excluding a whole file rather than
 * by #if inside one. The ATmega32U4 has no Timer2 at all, so it sets
 * TFW_FEATURE_TONE 0 and this file is simply not compiled -- which is the only
 * arrangement under which the build that ships is the build that was tested.
 */

#include "gpio.h"
#include "pwm.h"
#include "sched.h"
#include "tone.h"
#include "tfw/board.h"
#include "tfw/config.h"
#include "tfw/hal.h"

/* 1 while a tone sounds, which is on TFW_TONE_PIN and nowhere else. */
static uint8_t g_sounding;

static tfw_status_t stop(void)
{
    tfw_status_t st = tfw_hal_tone_stop();

    if (st == TFW_OK) {
        g_sounding = 0u;
    }
    return st;
}

uint8_t tfw_tone_holds(tfw_pin_t pin)
{
    return (uint8_t)(g_sounding && pin == TFW_TONE_PIN);
}

tfw_status_t tfw_tone_release(tfw_pin_t pin)
{
    return tfw_tone_holds(pin) ? stop() : TFW_OK;
}

tfw_status_t tfw_tone_cmd_start(tfw_reader_t *r, tfw_writer_t *w)
{
    tfw_pin_t    pin = tfw_read_u8(r);
    uint16_t    hz  = tfw_read_u16(r);
    tfw_pinref_t ref;
    tfw_status_t st;

    (void)w;
    /* First, so a pin the board or SPI reserves answers as every other GPIO
     * command answers on it. */
    st = tfw_gpio_resolve(pin, &ref);
    if (st != TFW_OK) {
        return st;
    }
    /* Tone is one timer driving one output-compare pin. Any other pin would
     * need the timer's other channel or bit-banging, and answering TFW_OK for a
     * pin that will never make a sound is worse than refusing: the host has no
     * way to discover that its speaker is on the wrong leg. */
    if (pin != TFW_TONE_PIN) {
        return TFW_ERR_UNSUPPORTED;
    }
    /* A timed hold or a connected PWM unit keeps the pin, at any rate. */
    if (tfw_sched_holds(pin) || tfw_pwm_holds(pin)) {
        return TFW_ERR_BUSY;
    }
    st = tfw_hal_tone_start(&ref, hz);
    if (st == TFW_OK) {
        g_sounding = (uint8_t)(hz != 0u);
    }
    return st;
}

tfw_status_t tfw_tone_cmd_stop(tfw_reader_t *r, tfw_writer_t *w)
{
    (void)r; (void)w;
    /* The hold stopped the tone when it took the pin. On some HALs a second
     * stop would drive the pin low under it. */
    if (tfw_sched_holds(TFW_TONE_PIN)) {
        return TFW_OK;
    }
    return stop();
}
