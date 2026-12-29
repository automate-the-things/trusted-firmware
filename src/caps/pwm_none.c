/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The stand-in linked in place of pwm.c in an image without the feature
 * (mk/firmware.mk's PWM_SRCS). sched.c asks both features for a pin with no #if,
 * so an image that links it has either pwm.c or this file: no pin is held, and
 * a release has nothing to stop.
 */

#include "pwm.h"

uint8_t tfw_pwm_holds(tfw_pin_t pin)
{
    (void)pin;
    return 0u;
}

tfw_status_t tfw_pwm_release(tfw_pin_t pin)
{
    (void)pin;
    return TFW_OK;
}
