/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's TF-M glue (#608 slice 4b): the IPC entry point
 * tfw_dice.yaml names, and the boot count and uptime ATTEST reports. Built
 * only inside TF-M (src/tz/tfm/CMakeLists.txt), never on host: it includes
 * the header TF-M generates from the manifest.
 *
 * The core's inputs come from tfw_dice_partition_inputs: dice_inputs_dev.c in
 * a development build (TFW_DICE_DEV_INPUTS, scripts/tfm-build.sh --dev-inputs,
 * make tfm-secure-dev), which initialises the core from fixed test values and
 * the non-secure image's hash in BL2's boot record (dice_boot_record.h), and
 * carries tfw_dice_dev_inputs_marker for the build's symbol check;
 * dice_inputs_none.c in any other, which leaves the core uninitialised, so
 * every message answers TFW_ERR_NOT_PROVISIONED. The boot count and uptime are
 * 0 until the partition has storage and a clock of its own (no ITS
 * dependency, plan Q1).
 */
#include <stdint.h>
#include "psa/service.h"
#include "psa_manifest/tfw_dice.h"
#include "dice_partition.h"

uint32_t tfw_dice_partition_boot(void) { return 0u; }

uint32_t tfw_dice_partition_uptime_ms(void) { return 0u; }

/* No inputs until a development build's init (or provisioning) sets it. */
static tfw_status_t s_init_status = TFW_ERR_NOT_PROVISIONED;

tfw_status_t tfw_dice_partition_init_status(void) { return s_init_status; }

void tfw_dice_partition_main(void)
{
    /* Kept: on a failure the dispatch answers TFW_ERR_CRYPTO, not
     * TFW_ERR_NOT_PROVISIONED (tfw_dice_partition_init_status). Called once,
     * so the attestation service is asked for one token in a boot. */
    s_init_status = tfw_dice_partition_inputs();

    for (;;) {
        psa_signal_t signals = psa_wait(PSA_WAIT_ANY, PSA_BLOCK);

        if ((signals & TFW_DICE_SERVICE_SIGNAL) != 0u) {
            tfw_dice_partition_serve(TFW_DICE_SERVICE_SIGNAL);
        }
    }
}
