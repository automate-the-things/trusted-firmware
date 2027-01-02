/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_ALIAS_TMPL_V3_H
#define TFW_CAPS_ALIAS_TMPL_V3_H

/*
 * Version 3's numbers for an image with ONE layer, "fw" (no application
 * linked), read by alias_tmpl.h through TFW_ALIAS_TMPL_HEADER when the
 * makefile links alias_tmpl_v3.c, and by nothing else. An image that links an
 * application names alias_tmpl_v3_app.h instead: the layer set is the image's
 * (claims-layout ADR decision 2), so each set has one constant length and the
 * template bakes its DER heads. alias_tmpl_v3.c asserts each number against
 * its bytes; what each one is, is in alias_tmpl.h.
 *
 * The claims set (170 bytes with a five-character version) keeps every
 * length above it in the 81 form, as version 1's 151 does: the prefix is
 * version 1's 264 bytes. A longer version can take any of them, the claims
 * set's own OCTET STRING too, to the 82 form (alias_tmpl_v3_der.h). The CSR's
 * Extensions pass 255 and take the 82 form, as version 2's do.
 */

#include <stdint.h>
#include "uccs_v3.h"

/* The image's layout numbers, which the build writes (scripts/ref_coswid.py
 * --layout-header, from mk/firmware.mk and, for the tests, mk/host.mk) into
 * alias_v3_layout.h on the include path: TFW_ALIAS_V3_SW_VERSION_LEN, the
 * software version's length, and each layer set's DER forms. It never holds
 * the tag-id: that and the version's bytes are in alias_v3_id.h, which only
 * alias_tmpl_v3.c includes, so a new tag-id recompiles that object alone. The
 * claims set's length follows from the version's. */
#include "alias_v3_layout.h"

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_V3_LEN(0u, 0u, TFW_ALIAS_V3_SW_VERSION_LEN)
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       9u
#define TFW_ALIAS_SOFT_CERT_STEPS  11u

/* The layer set: 0, "fw" only. alias_tmpl_v3.c passes the application's
 * layer to the encoder only where this is 1. */
#define TFW_ALIAS_V3_LAYER_APP     0u
/* The secure image's layer: 0. The certificate the DICE partition mints under
 * TF-M has it, and names alias_tmpl_v3_s.h instead. */
#define TFW_ALIAS_V3_LAYER_S       0u
/* The security-event record: 0, the image keeps none. An image that keeps it
 * names alias_tmpl_v3_hsm.h instead. */
#define TFW_ALIAS_V3_HSM           0u

/* The DER heads' forms, this layer set's from alias_v3_layout.h, and the
 * lengths they move. */
#define TFW_ALIAS_V3_F_CLAIMS    TFW_ALIAS_V3_FW_F_CLAIMS
#define TFW_ALIAS_V3_F_UCCS      TFW_ALIAS_V3_FW_F_UCCS
#define TFW_ALIAS_V3_F_EVID_OCT  TFW_ALIAS_V3_FW_F_EVID_OCT
#define TFW_ALIAS_V3_F_EVID_EXT  TFW_ALIAS_V3_FW_F_EVID_EXT
#define TFW_ALIAS_V3_F_EXTS_SEQ  TFW_ALIAS_V3_FW_F_EXTS_SEQ
#define TFW_ALIAS_V3_F_EXTS_TAG  TFW_ALIAS_V3_FW_F_EXTS_TAG
#include "alias_tmpl_v3_der.h"

#endif
