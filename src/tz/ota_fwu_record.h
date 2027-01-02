/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The update record (#1692): what became of the last OTA_ACTIVATE, kept over a
 * reset in PSA Internal Trusted Storage for src/tz/ota_fwu_psa.c. The service's
 * own state after a reset is the same for a trial that was reverted and for an
 * image MCUboot refused, so the record tells them apart.
 *
 * One object, replaced whole at each write:
 *
 *   [format:1][phase:1][installed][earlier]   an image is [number:4][measurement:32]
 *
 * little-endian; an unknown measurement is 32 zero bytes. Only the calls below
 * read or write it, and a status other than TFW_OK is always TFW_ERR_INTERNAL.
 */
#ifndef TFW_OTA_FWU_RECORD_H
#define TFW_OTA_FWU_RECORD_H

#include <stdint.h>
#include "tfw/boot.h"
#include "tfw/status.h"

/* The phases. All but TFW_FWU_NONE are stored: a value keeps its meaning. */
#define TFW_FWU_NONE       0u   /* no update is on record */
#define TFW_FWU_INSTALLED  1u   /* handed to MCUboot, for the next reset */
#define TFW_FWU_TRIAL      2u   /* the installed image runs unconfirmed */
#define TFW_FWU_CONFIRMING 3u   /* an authorized confirm began */
#define TFW_FWU_CONFIRMED  4u
#define TFW_FWU_FELL_BACK  5u   /* the trial ended without a proven confirm */
#define TFW_FWU_REFUSED    6u   /* MCUboot did not start the installed image */

typedef struct {
    uint32_t version;
    uint8_t  measurement[TFW_BOOT_MEASURE_LEN];
} tfw_fwu_image_t;

typedef struct {
    uint8_t         phase;
    tfw_fwu_image_t installed;
    tfw_fwu_image_t earlier;   /* the image that ran before it */
} tfw_fwu_record_t;

/* Reads the record at a start and settles it by the component's PSA_FWU_*
 * state and the running image's number, storing the phase it leaves. A record
 * of another length or format, or one that does not fit the two, is removed:
 * *rec is then TFW_FWU_NONE, as with none stored. *rec holds a record only on
 * TFW_OK. */
tfw_status_t tfw_fwu_record_settle(tfw_fwu_record_t *rec, uint8_t state, uint32_t running);

/* Replaces the stored record by *rec; one in TFW_FWU_NONE removes it. */
tfw_status_t tfw_fwu_record_store(const tfw_fwu_record_t *rec);

/* The image that runs in rec's phase, or NULL in TFW_FWU_NONE. */
const tfw_fwu_image_t *tfw_fwu_record_running(const tfw_fwu_record_t *rec);

#endif /* TFW_OTA_FWU_RECORD_H */
