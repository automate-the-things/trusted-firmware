/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_TONE_H
#define TFW_CAPS_TONE_H
#include "tfw/status.h"
#include "../core/reader.h"
#include "../core/writer.h"

/* The TONE and NO_TONE handlers, defined in tone.c alone: an image without the
 * feature has no table entry for either. Which feature drives a pin, and how
 * to stop it, is pwm.h's. */
tfw_status_t tfw_tone_cmd_start(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_tone_cmd_stop(tfw_reader_t *r, tfw_writer_t *w);
#endif
