/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_PWM_H
#define TFW_CAPS_PWM_H
#include "tfw/status.h"
#include "tfw/types.h"
#include "../core/reader.h"
#include "../core/writer.h"
tfw_status_t tfw_pwm_cmd_write(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_tone_cmd_start(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_tone_cmd_stop(tfw_reader_t *r, tfw_writer_t *w);

/* Which feature drives a pin. pwm.c and tone.c answer, or pwm_none.c and
 * tone_none.c in an image without the feature. The pin must be one the board
 * has: tfw_board_pin has answered TFW_OK for it. */

/* 1 while the pin's compare unit is connected by PWM_WRITE. */
uint8_t tfw_pwm_holds(tfw_pin_t pin);
/* 1 while a tone sounds on the pin. */
uint8_t tfw_tone_holds(tfw_pin_t pin);

/* Disconnect the pin's compare unit, or stop its tone, so that the output latch
 * drives it. TFW_OK with no HAL call for a pin the feature does not hold. A
 * stop the HAL refuses returns its status and leaves the pin held. */
tfw_status_t tfw_pwm_release(tfw_pin_t pin);
tfw_status_t tfw_tone_release(tfw_pin_t pin);
#endif
