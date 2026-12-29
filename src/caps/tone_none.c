/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The stand-in linked in place of tone.c in an image without the feature
 * (mk/firmware.mk's TONE_SRCS). sched.c asks both features for a pin with no #if,
 * so an image that links it has either tone.c or this file: no pin is held, and
 * a release has nothing to stop.
 */

#include "pwm.h"

uint8_t tfw_tone_holds(tfw_pin_t pin)
{
    (void)pin;
    return 0u;
}

tfw_status_t tfw_tone_release(tfw_pin_t pin)
{
    (void)pin;
    return TFW_OK;
}
