/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * No boot session: linked when BOOT_OTA=0, beside the HAL's recovery that stops.
 *
 * There is no loop to open a session in: the request is spent by the caller and
 * this returns at once, so the device boots its image.
 */

#include "../boot_recovery.h"

void tfw_boot_session_open(tfw_boot_platform_t *plat,
                          const tfw_boot_session_limits_t *lim)
{
    (void)plat;
    (void)lim;
}
