/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_ALIAS_TMPL_V3_APP_H
#define TFW_CAPS_ALIAS_TMPL_V3_APP_H

/*
 * Version 3's numbers for an image with TWO layers, "fw" and "app" (an
 * application linked): alias_tmpl_v3.h's counterpart, read the same way and
 * by the same template file, alias_tmpl_v3.c.
 *
 * The claims set (220 bytes with a five-character version) takes the SEQUENCE OF Extension past 255 bytes, so
 * it and the extensions [3] around it move from the 81 to the 82 form: the
 * prefix is two bytes longer than the one-layer set's, 266. A longer version
 * can move the inner heads too (alias_tmpl_v3_der.h).
 */

#include <stdint.h>
#include "uccs_v3.h"

/* The image's reference CoSWID tag-id and software version, which the build
 * writes (scripts/ref_coswid.py --id-header, from mk/firmware.mk and, for the
 * tests, mk/host.mk) into alias_v3_id.h on the include path:
 * TFW_ALIAS_V3_TAG_ID, the TFW_UCCS_V3_TAG_ID_LEN bytes as a comma-separated
 * list, and TFW_ALIAS_V3_SW_VERSION, the version as a string literal. The
 * claims set's length follows from the version's. */
#include "alias_v3_id.h"
#define TFW_ALIAS_V3_SW_VERSION_LEN (sizeof TFW_ALIAS_V3_SW_VERSION - 1u)

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_V3_LEN(1u, 0u, TFW_ALIAS_V3_SW_VERSION_LEN)
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       9u
#define TFW_ALIAS_SOFT_CERT_STEPS  11u

/* The layer set: 1, "fw" and "app". */
#define TFW_ALIAS_V3_LAYER_APP     1u

/* The DER heads' forms, this layer set's from alias_v3_id.h, and the
 * lengths they move. */
#define TFW_ALIAS_V3_F_CLAIMS    TFW_ALIAS_V3_APP_F_CLAIMS
#define TFW_ALIAS_V3_F_UCCS      TFW_ALIAS_V3_APP_F_UCCS
#define TFW_ALIAS_V3_F_EVID_OCT  TFW_ALIAS_V3_APP_F_EVID_OCT
#define TFW_ALIAS_V3_F_EVID_EXT  TFW_ALIAS_V3_APP_F_EVID_EXT
#define TFW_ALIAS_V3_F_EXTS_SEQ  TFW_ALIAS_V3_APP_F_EXTS_SEQ
#define TFW_ALIAS_V3_F_EXTS_TAG  TFW_ALIAS_V3_APP_F_EXTS_TAG
#include "alias_tmpl_v3_der.h"

#endif
