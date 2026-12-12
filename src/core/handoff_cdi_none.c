/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * No store for the CDI: linked beside handoff.c by the tiers whose provider
 * never reads it (the element, OPTIGA and unattested tiers, mk/firmware.mk).
 * Their providers only drain tfw_boot_handoff_take_cdi into a discard, so the
 * NULL here stands in for handoff_cdi.c's 32-byte store and the image keeps no
 * CDI in RAM at all (#55: the 328P element image's RAM budget).
 */
#include <stddef.h>

#include "handoff.h"

uint8_t *tfw_boot_handoff_cdi_store(void)
{
    return NULL;
}
