/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_ALIAS_TMPL_V3_S_H
#define TFW_CAPS_ALIAS_TMPL_V3_S_H

/*
 * Version 3's numbers for the certificate the DICE partition mints under TF-M
 * (src/tz/dice_core.c): TWO layers, "fw" the non-secure image and "s" the
 * secure image, which writes the certificate. alias_tmpl_v3.h's counterpart,
 * read the same way and by the same template file, alias_tmpl_v3.c.
 *
 * The claims set (213 bytes with a five-character version) is the one-layer
 * set and the "s" file-entry, 43 bytes. That takes the SEQUENCE OF Extension
 * past 255 bytes at every version length, so it and the extensions [3] around
 * it are in the 82 form.
 */

#include <stdint.h>
#include "uccs_v3.h"

/* The image's layout numbers, as alias_tmpl_v3.h takes them. */
#include "alias_v3_layout.h"

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_V3_S_LEN(0u, 0u, TFW_ALIAS_V3_SW_VERSION_LEN)
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       9u
#define TFW_ALIAS_SOFT_CERT_STEPS  11u

/* The layer set: "fw" and "s". An application runs on the non-secure side,
 * and its evidence does not reach the partition. */
#define TFW_ALIAS_V3_LAYER_APP     0u
#define TFW_ALIAS_V3_LAYER_S       1u
/* The security-event record: 0, the secure image keeps none. */
#define TFW_ALIAS_V3_HSM           0u

/* The DER heads' forms, this layer set's from alias_v3_layout.h, and the
 * lengths they move. */
#define TFW_ALIAS_V3_F_CLAIMS    TFW_ALIAS_V3_FW_S_F_CLAIMS
#define TFW_ALIAS_V3_F_UCCS      TFW_ALIAS_V3_FW_S_F_UCCS
#define TFW_ALIAS_V3_F_EVID_OCT  TFW_ALIAS_V3_FW_S_F_EVID_OCT
#define TFW_ALIAS_V3_F_EVID_EXT  TFW_ALIAS_V3_FW_S_F_EVID_EXT
#define TFW_ALIAS_V3_F_EXTS_SEQ  TFW_ALIAS_V3_FW_S_F_EXTS_SEQ
#define TFW_ALIAS_V3_F_EXTS_TAG  TFW_ALIAS_V3_FW_S_F_EXTS_TAG
#include "alias_tmpl_v3_der.h"

#endif
