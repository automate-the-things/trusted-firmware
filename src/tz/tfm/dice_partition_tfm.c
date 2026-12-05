/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's TF-M glue (#608 slice 4b): the IPC entry point
 * tfw_dice.yaml names, and the boot count and uptime ATTEST reports. Built
 * only inside TF-M (src/tz/tfm/CMakeLists.txt), never on host: it includes
 * the header TF-M generates from the manifest.
 *
 * Development inputs (plan Q6, Q7): nothing provisions a UDS yet and the
 * boot record BL2 hands over is not read yet. Only a development build
 * (TFW_DICE_DEV_INPUTS, set by scripts/tfm-build.sh --dev-inputs and make
 * tfm-secure-dev) initialises the core, from fixed test values at the
 * software tier, and the evidence it signs is development evidence; that
 * build carries tfw_dice_dev_inputs_marker, which the build's symbol check
 * looks for. Any other build leaves the core uninitialised, so every message
 * answers TFW_ERR_NOT_PROVISIONED. The boot count and uptime are 0 until the
 * partition has storage and a clock of its own (no ITS dependency, plan Q1).
 */
#include <stddef.h>
#include <stdint.h>
#include "psa/service.h"
#include "psa_manifest/tfw_dice.h"
#include "tfw/protocol.h"
#include "dice_partition.h"
#include "../dice_core.h"
#include "../../core/secure_zero.h"

#ifdef TFW_DICE_DEV_INPUTS
extern const tfw_dice_crypto_t tfw_dice_crypto_psa;

/* In the image only when the fixed test inputs are (init_dev_inputs reads it,
 * so it is linked whenever they are): scripts/tfm-build.sh
 * refuses it in a non-development build and requires it in a development
 * one. */
__attribute__((used))
const char tfw_dice_dev_inputs_marker[] = "tfw-dice-dev-inputs";

/* A fixed development value: tag, tag + 1, ... */
static void dev_value(uint8_t *out, size_t n, uint8_t tag)
{
    for (size_t i = 0; i < n; i++) {
        out[i] = (uint8_t)(tag + i);
    }
}

/* Initialises the core from the fixed test inputs. */
static tfw_status_t init_dev_inputs(void)
{
    uint8_t      uds[32];
    uint8_t      cdi[32];
    uint8_t      ueid[TFW_ATTEST_ID_LEN];
    uint8_t      fw_hash[32];
    tfw_dice_inputs_t in = { uds, cdi, ueid, fw_hash, TFW_CRYPTO_SOFTWARE };
    tfw_status_t st;

    /* A read the linker cannot drop, so --gc-sections keeps the marker. */
    (void)*(volatile const char *)tfw_dice_dev_inputs_marker;
    dev_value(uds, sizeof uds, 0x10u);
    dev_value(cdi, sizeof cdi, 0x30u);
    dev_value(ueid, sizeof ueid, 0x50u);
    dev_value(fw_hash, sizeof fw_hash, 0x70u);
    st = tfw_dice_core_init(&tfw_dice_crypto_psa, &in);
    tfw_secure_zero(uds, sizeof uds);
    tfw_secure_zero(cdi, sizeof cdi);
    return st;
}
#endif /* TFW_DICE_DEV_INPUTS */

uint32_t tfw_dice_partition_boot(void) { return 0u; }

uint32_t tfw_dice_partition_uptime_ms(void) { return 0u; }

/* No inputs until a development build's init (or provisioning) sets it. */
static tfw_status_t s_init_status = TFW_ERR_NOT_PROVISIONED;

tfw_status_t tfw_dice_partition_init_status(void) { return s_init_status; }

void tfw_dice_partition_main(void)
{
#ifdef TFW_DICE_DEV_INPUTS
    /* Kept: on a failure the dispatch answers TFW_ERR_CRYPTO, not
     * TFW_ERR_NOT_PROVISIONED (tfw_dice_partition_init_status). */
    s_init_status = init_dev_inputs();
#endif

    for (;;) {
        psa_signal_t signals = psa_wait(PSA_WAIT_ANY, PSA_BLOCK);

        if ((signals & TFW_DICE_SERVICE_SIGNAL) != 0u) {
            tfw_dice_partition_serve(TFW_DICE_SERVICE_SIGNAL);
        }
    }
}
