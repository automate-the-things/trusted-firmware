/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Where the CDI waits for its provider: linked beside handoff.c by the tiers
 * whose provider reads it (mk/firmware.mk). The element, OPTIGA and
 * unattested tiers link handoff_cdi_none.c instead, and keep these
 * TFW_BOOT_MEASURE_LEN bytes of RAM out of the image (#55: the 328P element
 * image).
 */
#include "handoff.h"

static uint8_t cdi[TFW_BOOT_MEASURE_LEN];

uint8_t *tfw_boot_handoff_cdi_store(void)
{
    return cdi;
}
