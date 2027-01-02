/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_ALIAS_TMPL_V3_APP_HSM_H
#define TFW_CAPS_ALIAS_TMPL_V3_APP_HSM_H

/*
 * Version 3's numbers for an image with TWO layers, "fw" and "app", that
 * keeps the security-event record (HSM=1): alias_tmpl_v3_app.h's counterpart,
 * read the same way and by the same template file, alias_tmpl_v3.c.
 *
 * The claims set (258 bytes with a five-character version) is the two-layer
 * set and submods (266), the record's digest, 43 bytes. It passes 255 bytes
 * with a version of three characters or more, and then its own OCTET STRING
 * head is in the 82 form with every head around it.
 */

#include <stdint.h>
#include "uccs_v3.h"

/* The image's layout numbers, as alias_tmpl_v3.h takes them. */
#include "alias_v3_layout.h"

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_V3_LEN(1u, 1u, TFW_ALIAS_V3_SW_VERSION_LEN)
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       9u
#define TFW_ALIAS_SOFT_CERT_STEPS  11u

/* The layer set: 1, "fw" and "app". */
#define TFW_ALIAS_V3_LAYER_APP     1u
/* The secure image's layer: 0, the image has no secure side of its own. */
#define TFW_ALIAS_V3_LAYER_S       0u
/* The security-event record: 1, the mint takes its digest. */
#define TFW_ALIAS_V3_HSM           1u

/* The DER heads' forms, this layer set's from alias_v3_layout.h, and the
 * lengths they move. */
#define TFW_ALIAS_V3_F_CLAIMS    TFW_ALIAS_V3_APP_HSM_F_CLAIMS
#define TFW_ALIAS_V3_F_UCCS      TFW_ALIAS_V3_APP_HSM_F_UCCS
#define TFW_ALIAS_V3_F_EVID_OCT  TFW_ALIAS_V3_APP_HSM_F_EVID_OCT
#define TFW_ALIAS_V3_F_EVID_EXT  TFW_ALIAS_V3_APP_HSM_F_EVID_EXT
#define TFW_ALIAS_V3_F_EXTS_SEQ  TFW_ALIAS_V3_APP_HSM_F_EXTS_SEQ
#define TFW_ALIAS_V3_F_EXTS_TAG  TFW_ALIAS_V3_APP_HSM_F_EXTS_TAG
#include "alias_tmpl_v3_der.h"

#endif
