/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <string.h>

#include "handoff.h"
#include "tfw/hal.h"
#include "boot_measure.h"
#include "secure_zero.h"

static uint8_t have;
static uint8_t tier;
static uint8_t have_cdi;
static uint8_t measurement[TFW_BOOT_MEASURE_LEN];
static uint8_t reset_cause;

/* Where the CDI waits for its provider. A tier whose provider never reads the
 * CDI (the element, OPTIGA and unattested tiers) links handoff_cdi_none.c,
 * whose store is NULL, and this default with its 32 bytes of RAM drops out of
 * the image (#55: the 328P element image). */
__attribute__((weak)) uint8_t *tfw_boot_handoff_cdi_store(void)
{
    static uint8_t store[TFW_BOOT_MEASURE_LEN];
    return store;
}

void tfw_boot_handoff_init(void)
{
    uint8_t    *block = tfw_hal_handoff_block();
    uint8_t    *seed  = tfw_boot_handoff_seed_store();
    uint8_t    *kept  = tfw_boot_handoff_cdi_store();
    uint8_t     scratch[TFW_BOOT_MEASURE_LEN];
    uint8_t    *cdi   = (kept != NULL) ? kept : scratch;
    uint32_t    image_version;
    tfw_status_t st;

    have     = 0u;
    have_cdi = 0u;

    st = tfw_boot_handoff_parse(block, &tier, cdi, measurement,
                               &image_version, &reset_cause, seed);
    if (st == TFW_OK) {
        uint8_t i, cdi_is_zero = 1u;

        have = 1u;

        /*
         * A valid block with an all-zero CDI is tfw-boot's OWN "unprovisioned"
         * signal -- boot/boot_main.c hands one off verbatim rather than
         * refusing to boot, precisely so the application can see an
         * unprovisioned device for what it is. A crypto provider that treated
         * this as a usable key would produce evidence that verifies against
         * the one key every unprovisioned build shares -- the exact failure
         * tfw_crypto_soft_uds's own placeholder-refusal exists to prevent one
         * layer down. So it is not offered as a CDI at all: `have_cdi` stays
         * 0 and `tfw_boot_handoff_take_cdi` reports nothing to take.
         *
         * This is NOT the same as "no valid handoff" -- `have` is still 1,
         * and a provider naming this tier must stay unprovisioned rather
         * than falling back to a locally derived identity, or its signature
         * would not correspond to the real measurement this same handoff
         * hands FWHash. See src/crypto/soft/provider.c's own comment on the
         * point and docs/dice-attestation/architecture.md.
         */
        for (i = 0u; i < TFW_BOOT_MEASURE_LEN; i++) {
            if (cdi[i] != 0u) { cdi_is_zero = 0u; }
        }
        /* With no store, nothing will take it: it is not offered. */
        have_cdi = (uint8_t)((cdi_is_zero || kept == NULL) ? 0u : 1u);
    } else {
        /* The DeviceID seed (version 4) is kept where something reads it
         * (handoff_seed.c); an image without the P-256 DeviceID has nowhere
         * to keep it, and a NULL store folds this away (#173). */
        if (seed != NULL) {
            tfw_secure_zero(seed, TFW_BOOT_SEED_LEN);
        }
        memset(measurement, 0, sizeof measurement);
        tier        = 0u;
        reset_cause = 0u;
    }
    /* A CDI nobody keeps, or one that is not offered, does not outlive this call. */
    if (!have_cdi) {
        tfw_secure_zero(cdi, TFW_BOOT_MEASURE_LEN);
    }
    tfw_secure_zero(scratch, sizeof scratch);

    /* Consumed. Whatever the parse decided, the raw block does not outlive
     * this call -- a stack that later grows this far finds zero, not a CDI. */
    tfw_secure_zero(block, TFW_BOOT_HANDOFF_LEN);
}

const uint8_t *tfw_boot_handoff_measurement(void)
{
    return have ? measurement : 0;
}

const uint8_t *tfw_boot_handoff_fw_hash(void)
{
    /* .bss before init, and memset by init on every path that leaves `have`
     * at 0: the buffer is the zero answer until a valid handoff fills it. */
    return measurement;
}

uint8_t tfw_boot_handoff_reset_cause(uint8_t *out)
{
    if (!have) {
        return 0u;
    }
    *out = reset_cause;
    return 1u;
}

const uint8_t *tfw_boot_handoff_tier(void)
{
    return have ? &tier : 0;
}

uint8_t tfw_boot_handoff_take_cdi(uint8_t out[TFW_BOOT_MEASURE_LEN])
{
    uint8_t *cdi = tfw_boot_handoff_cdi_store();

    if (!have_cdi || cdi == NULL) {
        return 0u;
    }
    memcpy(out, cdi, TFW_BOOT_MEASURE_LEN);
    tfw_secure_zero(cdi, TFW_BOOT_MEASURE_LEN);
    have_cdi = 0u;
    return 1u;
}
