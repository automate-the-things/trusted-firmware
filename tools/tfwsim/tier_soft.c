/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The software tier's side of tfwsim. --uds plays a soft tfw-boot holding that
 * UDS (test/mock/boot_soft_mock.c): the application gets the CDI and the
 * DeviceID seed in the handoff and never the UDS (#173), so the soft root
 * derives its P-256 DeviceID from the seed and signs ES256 under it (#48,
 * #130): the end-to-end tests in sdk/go need a device that has an identity
 * without an element. Unset, nothing is handed off and the device is
 * unprovisioned and says so.
 *
 * An option it does not offer is an error in main.c rather than silently
 * ignored -- `tfwsim --eeprom x` must not quietly start a device that never
 * saw the file.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tier.h"
#include "sim_hex.h"
#include "boot_soft_mock.h"
#include "uds_mock.h"

static uint8_t uds[32];
static uint8_t have_uds;

int tfwsim_tier_option(int argc, char **argv)
{
    if (strcmp(argv[0], "--uds") != 0) {
        return 0;
    }
    if (argc < 2 || hex_bytes(argv[1], strlen(argv[1]), uds, sizeof uds) < 0) {
        fprintf(stderr, "tfwsim: --uds: want 64 hex characters (32 bytes)\n");
        return -1;
    }
    have_uds = 1u;
    return 2;
}

const char *tfwsim_tier_usage(void)
{
    return " [--uds HEX64]";
}

/* What a soft tfw-boot leaves for the application (#173): a version-4 handoff
 * with the CDI and the DeviceID seed, both derived from the UDS, which stays
 * here. The measurement is zero, as the FWHash of a build with no handoff
 * always was. With no --uds nothing is handed off and the device is
 * unprovisioned. */
void tfwsim_tier_seed(void)
{
    static const uint8_t measurement[32];

    tfw_mock_set_uds(NULL);
    if (have_uds) {
        tfw_mock_boot_soft_block(uds, measurement);
    }
}
