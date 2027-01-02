/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's development inputs (#608 slice 4b, plan Q6, Q7):
 * nothing provisions a UDS yet, so a development build initialises the core
 * from fixed test values, and the evidence it signs is development evidence.
 * The measurements alone are the device's own: the hashes of the secure and the
 * non-secure image BL2 booted (dice_boot_record.h). The tier is TrustZone's
 * (owner question 323), as the non-secure client reports it in CAPS: the
 * DeviceID key is TF-M's Crypto partition's (dice_crypto_psa.c), so the
 * evidence's AlgID and the alias certificate name the root CAPS names.
 * src/tz/tfm/CMakeLists.txt compiles this file in place of dice_inputs_none.c
 * only when TFW_DICE_DEV_INPUTS is on (scripts/tfm-build.sh --dev-inputs, make
 * tfm-secure-dev); the choice is the build's, so the C has no conditional.
 */
#include <stddef.h>
#include <stdint.h>
#include "tfw/protocol.h"
#include "dice_boot_record.h"
#include "dice_partition.h"
#include "../dice_core.h"
#include "../../core/secure_zero.h"

extern const tfw_dice_crypto_t tfw_dice_crypto_psa;

/* In the image only when the fixed test inputs are (tfw_dice_partition_inputs
 * reads it, so it is linked whenever they are): scripts/tfm-build.sh refuses
 * it in a non-development build and requires it in a development one. */
__attribute__((used))
const char tfw_dice_dev_inputs_marker[] = "tfw-dice-dev-inputs";

/* A fixed development value: tag, tag + 1, ... */
static void dev_value(uint8_t *out, size_t n, uint8_t tag)
{
    for (size_t i = 0; i < n; i++) {
        out[i] = (uint8_t)(tag + i);
    }
}

tfw_status_t tfw_dice_partition_inputs(void)
{
    uint8_t      uds[32];
    uint8_t      cdi[32];
    uint8_t      ueid[TFW_ATTEST_ID_LEN];
    tfw_dice_boot_record_t record;
    /* The key sits in the Crypto partition (the TrustZone tier, as CAPS says),
     * but the UDS and CDI are fixed public values: dev_inputs keeps the
     * signed certificate's development provenance (notSecure, the software
     * root type) whatever tier CAPS reports (SPEC.md). */
    tfw_dice_inputs_t in = { uds, cdi, ueid, record.non_secure, TFW_CRYPTO_TRUSTZONE, 1u, NULL };
    tfw_status_t st;

    /* A read the linker cannot drop, so --gc-sections keeps the marker. */
    (void)*(volatile const char *)tfw_dice_dev_inputs_marker;
    dev_value(uds, sizeof uds, 0x10u);
    dev_value(cdi, sizeof cdi, 0x30u);
    dev_value(ueid, sizeof ueid, 0x50u);
    /* A refused record leaves zeros, which version 1 names as the firmware's
     * hash, and no secure hash, without which version 3 mints nothing. */
    if (tfw_dice_boot_record_hashes(&record) == TFW_OK) {
        in.s_hash = record.secure;
    }
    st = tfw_dice_core_init(&tfw_dice_crypto_psa, &in);
    tfw_secure_zero(uds, sizeof uds);
    tfw_secure_zero(cdi, sizeof cdi);
    return st;
}
