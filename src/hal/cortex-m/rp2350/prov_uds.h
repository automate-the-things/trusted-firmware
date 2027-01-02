/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* What the RP2350's half of UDS provisioning (prov_uds.c) has beside
 * src/caps/provision_uds.h. No image links it. */
#ifndef TFW_HAL_RP2350_PROV_UDS_H
#define TFW_HAL_RP2350_PROV_UDS_H

#include "tfw/status.h"

/* For the part's start, before any other use of the UDS: writes the last lock
 * of a whole page when a power loss took it. Nothing else is written, and a
 * blank page stays blank. TFW_OK when nothing is missing either;
 * TFW_ERR_BAD_STATE for a page that is torn or not this sequence's. */
tfw_status_t tfw_rp_prov_finish(void);

#endif /* TFW_HAL_RP2350_PROV_UDS_H */
