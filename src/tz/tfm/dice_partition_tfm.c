/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's TF-M glue (#608 slice 4b): the IPC entry point
 * tfw_dice.yaml names, and the boot count and uptime ATTEST reports. Built
 * only inside TF-M (src/tz/tfm/CMakeLists.txt), never on host: it includes
 * the header TF-M generates from the manifest.
 *
 * Development inputs (plan Q6, Q7): nothing provisions a UDS yet and the
 * boot record BL2 hands over is not read yet, so the core is initialised
 * from fixed test values, at the software tier, and the evidence it signs is
 * development evidence. The boot count and uptime are 0 until the partition
 * has storage and a clock of its own (no ITS dependency, plan Q1).
 */
#include <stddef.h>
#include <stdint.h>
#include "psa/service.h"
#include "psa_manifest/tfw_dice.h"
#include "tfw/protocol.h"
#include "dice_partition.h"
#include "../dice_core.h"
#include "../../core/secure_zero.h"

extern const tfw_dice_crypto_t tfw_dice_crypto_psa;

/* A fixed development value: tag, tag + 1, ... */
static void dev_value(uint8_t *out, size_t n, uint8_t tag)
{
    for (size_t i = 0; i < n; i++) {
        out[i] = (uint8_t)(tag + i);
    }
}

uint32_t tfw_dice_partition_boot(void) { return 0u; }

uint32_t tfw_dice_partition_uptime_ms(void) { return 0u; }

void tfw_dice_partition_main(void)
{
    uint8_t uds[32];
    uint8_t cdi[32];
    uint8_t ueid[TFW_ATTEST_ID_LEN];
    uint8_t fw_hash[32];
    tfw_dice_inputs_t in = { uds, cdi, ueid, fw_hash, TFW_CRYPTO_SOFTWARE };

    dev_value(uds, sizeof uds, 0x10u);
    dev_value(cdi, sizeof cdi, 0x30u);
    dev_value(ueid, sizeof ueid, 0x50u);
    dev_value(fw_hash, sizeof fw_hash, 0x70u);
    /* On a failure every message is answered as not provisioned. */
    (void)tfw_dice_core_init(&tfw_dice_crypto_psa, &in);
    tfw_secure_zero(uds, sizeof uds);
    tfw_secure_zero(cdi, sizeof cdi);

    for (;;) {
        psa_signal_t signals = psa_wait(PSA_WAIT_ANY, PSA_BLOCK);

        if ((signals & TFW_DICE_SERVICE_SIGNAL) != 0u) {
            tfw_dice_partition_serve(TFW_DICE_SERVICE_SIGNAL);
        }
    }
}
