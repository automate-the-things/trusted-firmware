/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's entry (#608 slice 4): the PSA service dispatch over
 * the DICE core. The partition's own code, never included by the
 * non-secure side; the message numbering both share is include/tfw/dice_psa.h.
 */
#ifndef TFW_TZ_TFM_DICE_PARTITION_H
#define TFW_TZ_TFM_DICE_PARTITION_H

#include <stdint.h>
#include "psa/service.h"

/* Answers one message: checks its type and vectors against dice_psa.h, reads
 * the in-vectors with psa_read into secure buffers, calls the core, and on
 * TFW_OK writes the out-vectors with psa_write. Returns the reply status. The
 * shape a TF-M stateless (SFN) service function has. */
psa_status_t tfw_dice_partition_dispatch(const psa_msg_t *msg);

/* Takes the message pending on signal with psa_get, dispatches it and
 * answers it with psa_reply: one turn of an IPC partition's loop. */
void tfw_dice_partition_serve(psa_signal_t signal);

/* The partition's IPC entry point (tfw_dice.yaml): initialises the core, then
 * serves the service signal forever. TF-M only (dice_partition_tfm.c). */
void tfw_dice_partition_main(void);

/* The partition's own boot count and uptime for ATTEST (dice_core.h: never
 * the caller's). Supplied by the partition's platform glue (slice 4b) and on
 * host by the test. */
uint32_t tfw_dice_partition_boot(void);
uint32_t tfw_dice_partition_uptime_ms(void);

#endif /* TFW_TZ_TFM_DICE_PARTITION_H */
