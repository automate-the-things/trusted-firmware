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
#include "tfw/status.h"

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

/* What the partition's tfw_dice_core_init returned at start: TFW_OK,
 * TFW_ERR_NOT_PROVISIONED when the partition had no inputs to give it, or the
 * failure. When the core answers TFW_ERR_NOT_PROVISIONED and this is a
 * failure other than "no inputs", the dispatch answers TFW_ERR_CRYPTO, so a
 * failed init is told apart from an unprovisioned device. Supplied by the
 * platform glue and on host by the test. */
tfw_status_t tfw_dice_partition_init_status(void);

/* Gives the core its inputs at start and answers tfw_dice_core_init's status,
 * or TFW_ERR_NOT_PROVISIONED when there are none. TF-M only, one of two files
 * the build chooses: dice_inputs_dev.c (fixed test inputs, a development build
 * only) or dice_inputs_none.c. */
tfw_status_t tfw_dice_partition_inputs(void);

#endif /* TFW_TZ_TFM_DICE_PARTITION_H */
