/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The update record over PSA Internal Trusted Storage: ota_fwu_record.h. */
#include <string.h>

#include "psa/internal_trusted_storage.h"
#include "psa/update.h"

#include "tfw/boot.h"
#include "boot_le.h"
#include "ota_fwu_record.h"

/* The partition's own number space: this object is its only one. */
#define RECORD_UID   ((psa_storage_uid_t)1u)
#define FORMAT       1u

#define IMAGE_LEN    (4u + TFW_BOOT_MEASURE_LEN)
#define AT_FORMAT    0u
#define AT_PHASE     1u
#define AT_INSTALLED 2u
#define AT_EARLIER   (AT_INSTALLED + IMAGE_LEN)
#define RECORD_LEN   (AT_EARLIER + IMAGE_LEN)

static void put_image(uint8_t *p, const tfw_fwu_image_t *image)
{
    tfw_boot_wr_u32(p, image->version);
    memcpy(&p[4], image->measurement, TFW_BOOT_MEASURE_LEN);
}

static void get_image(const uint8_t *p, tfw_fwu_image_t *image)
{
    image->version = tfw_boot_rd_u32(p);
    memcpy(image->measurement, &p[4], TFW_BOOT_MEASURE_LEN);
}

tfw_status_t tfw_fwu_record_store(const tfw_fwu_record_t *rec)
{
    uint8_t      raw[RECORD_LEN];
    psa_status_t st;

    if (rec->phase == TFW_FWU_NONE) {
        st = psa_its_remove(RECORD_UID);
        if (st == PSA_ERROR_DOES_NOT_EXIST) {
            st = PSA_SUCCESS;
        }
    } else {
        raw[AT_FORMAT] = FORMAT;
        raw[AT_PHASE]  = rec->phase;
        put_image(&raw[AT_INSTALLED], &rec->installed);
        put_image(&raw[AT_EARLIER], &rec->earlier);
        st = psa_its_set(RECORD_UID, sizeof raw, raw, PSA_STORAGE_FLAG_NONE);
    }
    return st == PSA_SUCCESS ? TFW_OK : TFW_ERR_INTERNAL;
}

/* The phase a start leaves: the settle table of the row. */
static uint8_t settled(const tfw_fwu_record_t *rec, uint8_t state, uint32_t running)
{
    const uint8_t installed = running == rec->installed.version;
    const uint8_t earlier   = running == rec->earlier.version;

    if (state == PSA_FWU_TRIAL) {
        return (installed && (rec->phase == TFW_FWU_INSTALLED || rec->phase == TFW_FWU_TRIAL))
                   ? TFW_FWU_TRIAL : TFW_FWU_NONE;
    }
    if (state != PSA_FWU_READY) {
        return TFW_FWU_NONE;
    }
    switch (rec->phase) {
    case TFW_FWU_INSTALLED:
        return earlier ? TFW_FWU_REFUSED : TFW_FWU_NONE;
    case TFW_FWU_TRIAL:
        return earlier ? TFW_FWU_FELL_BACK : TFW_FWU_NONE;
    case TFW_FWU_CONFIRMING:
        /* The earlier number first: with equal ones nothing proves the confirm. */
        if (earlier) {
            return TFW_FWU_FELL_BACK;
        }
        return installed ? TFW_FWU_CONFIRMED : TFW_FWU_NONE;
    case TFW_FWU_CONFIRMED:
        return installed ? TFW_FWU_CONFIRMED : TFW_FWU_NONE;
    default:   /* TFW_FWU_FELL_BACK, TFW_FWU_REFUSED */
        return earlier ? rec->phase : TFW_FWU_NONE;
    }
}

tfw_status_t tfw_fwu_record_settle(tfw_fwu_record_t *rec, uint8_t state, uint32_t running)
{
    /* One byte more than a record, so that a longer object is seen. */
    uint8_t      raw[RECORD_LEN + 1u];
    size_t       len = 0u;
    uint8_t      found;
    psa_status_t st;

    memset(rec, 0, sizeof *rec);
    st = psa_its_get(RECORD_UID, 0u, sizeof raw, raw, &len);
    if (st == PSA_ERROR_DOES_NOT_EXIST) {
        return TFW_OK;
    }
    if (st != PSA_SUCCESS) {
        return TFW_ERR_INTERNAL;
    }
    if (len != RECORD_LEN || raw[AT_FORMAT] != FORMAT ||
        raw[AT_PHASE] < TFW_FWU_INSTALLED || raw[AT_PHASE] > TFW_FWU_REFUSED) {
        return tfw_fwu_record_store(rec);
    }
    found = raw[AT_PHASE];
    rec->phase = found;
    get_image(&raw[AT_INSTALLED], &rec->installed);
    get_image(&raw[AT_EARLIER], &rec->earlier);
    rec->phase = settled(rec, state, running);
    if (rec->phase == found) {
        return TFW_OK;
    }
    /* Which of the two images runs is then not known. */
    if (found == TFW_FWU_CONFIRMING && rec->installed.version == rec->earlier.version) {
        memset(rec->earlier.measurement, 0, sizeof rec->earlier.measurement);
    }
    return tfw_fwu_record_store(rec);
}

const tfw_fwu_image_t *tfw_fwu_record_running(const tfw_fwu_record_t *rec)
{
    switch (rec->phase) {
    case TFW_FWU_NONE:
        return NULL;
    case TFW_FWU_TRIAL:
    case TFW_FWU_CONFIRMING:
    case TFW_FWU_CONFIRMED:
        return &rec->installed;
    default:   /* TFW_FWU_INSTALLED, TFW_FWU_FELL_BACK, TFW_FWU_REFUSED */
        return &rec->earlier;
    }
}
