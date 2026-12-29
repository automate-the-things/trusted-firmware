/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* boot/hal/cortex-m/mcxn94x/boot_els.c -- tfw-boot DICE layer 0 on the
 * MCXN947's ELS, BOOT_TIER=enclave (#426 slice 5). See boot_els.h.
 *
 * boot_main.c calls tfw_boot_cdi_derive() only from tfw_boot_hand_over(),
 * which runs only after tfw_boot_evaluate() accepted the image's P-256
 * signature: a refused image never reaches this file's ELS commands, and
 * tfw_boot_cdi_init(), called before the verify, touches no register.
 *
 * The derivation:
 *   1. enable ELS;
 *   2. CKDF the device key into the layer 0 intermediate;
 *   3. HKDF the intermediate into the CDI slot, the measured image hash as
 *      the derivation data;
 *   4. delete the intermediate. The SDK names no lock for a key slot, so
 *      the lock is not confirmed and the intermediate is deleted instead;
 *   5. hand over (boot_els_hand_over(), the one function an export-to-RAM
 *      ruling on Q2 would change).
 * Any failure deletes the intermediate and the CDI, so no slot of this
 * file stays live, and returns the error without handing over.
 */
#include <stdint.h>
#include <string.h>

#include "boot_cdi.h"
#include "tfw/boot.h"
#include "tfw/types.h"
#include "core/secure_zero.h"
#include "els.h"
#include "boot_els.h"

tfw_status_t tfw_boot_cdi_init(void)
{
    /* Before the verify: no ELS register access here. */
    return TFW_OK;
}

uint8_t tfw_boot_cdi_tier(void)
{
    /* The CDI stays in an ELS slot: the application's enclave tier
     * (src/crypto/mcxn94x/provider_els.c) accepts only this handoff. */
    return (uint8_t)TFW_CRYPTO_SOC_ENCLAVE;
}

static void boot_els_scrub(void)
{
    (void)tfw_els_delete(TFW_BOOT_ELS_L0_SLOT);
    (void)tfw_els_delete(TFW_BOOT_ELS_CDI_SLOT);
}

/* The handover of the CDI to layer 1: it stays in TFW_BOOT_ELS_CDI_SLOT
 * and the RAM copy boot_main.c passes in is zeroed, never filled (Q2, the
 * owner's: CDI in an ELS slot, never exported; single-world application).
 * An export-to-RAM ruling changes this function only. */
static tfw_status_t boot_els_hand_over(uint8_t cdi[TFW_BOOT_MEASURE_LEN])
{
    tfw_secure_zero(cdi, TFW_BOOT_MEASURE_LEN);
    return TFW_OK;
}

tfw_status_t tfw_boot_cdi_derive(const uint8_t measurement[TFW_BOOT_MEASURE_LEN],
                                 uint8_t cdi[TFW_BOOT_MEASURE_LEN])
{
    static const uint8_t label[TFW_ELS_CKDF_DATA_LEN] = TFW_BOOT_ELS_L0_LABEL;
    tfw_status_t st;

    if (measurement == NULL || cdi == NULL) {
        return TFW_ERR_RANGE;
    }
    tfw_secure_zero(cdi, TFW_BOOT_MEASURE_LEN);

    st = tfw_els_enable();
    if (st == TFW_OK) {
        st = tfw_els_kdf(TFW_ELS_KDF_CKDF, TFW_BOOT_ELS_DUK_SLOT,
                         TFW_BOOT_ELS_L0_SLOT, TFW_BOOT_ELS_L0_PROPS, label);
    }
    if (st == TFW_OK) {
        st = tfw_els_kdf(TFW_ELS_KDF_HKDF, TFW_BOOT_ELS_L0_SLOT,
                         TFW_BOOT_ELS_CDI_SLOT, TFW_BOOT_ELS_CDI_PROPS,
                         measurement);
    }
    if (st == TFW_OK) {
        /* The lock of the derivation input: not confirmed, deleted. */
        st = tfw_els_delete(TFW_BOOT_ELS_L0_SLOT);
    }
    if (st != TFW_OK) {
        boot_els_scrub();
        return st;
    }
    return boot_els_hand_over(cdi);
}

tfw_status_t tfw_boot_cdi_device_seed(uint8_t seed[TFW_BOOT_SEED_LEN])
{
    /* The DeviceID key is layer 1's to derive from the CDI slot in ELS. */
    if (seed != NULL) {
        tfw_secure_zero(seed, TFW_BOOT_SEED_LEN);
    }
    return TFW_ERR_UNSUPPORTED;
}

tfw_status_t tfw_boot_floor_read(uint32_t *out)
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

tfw_status_t tfw_boot_floor_write(uint32_t value)
{
    (void)value;
    return TFW_ERR_UNSUPPORTED;
}
