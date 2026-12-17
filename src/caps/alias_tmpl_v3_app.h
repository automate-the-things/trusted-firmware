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
 * prefix is two bytes longer than the one-layer set's, 266.
 */

#include <stdint.h>
#include "uccs_v3.h"

/* The image's reference CoSWID tag-id and software version, which the build
 * names (mk/firmware.mk; mk/host.mk for the tests): TFW_ALIAS_V3_TAG_ID, the
 * TFW_UCCS_V3_TAG_ID_LEN bytes as a comma-separated list, and
 * TFW_ALIAS_V3_SW_VERSION, the version as a string literal. The claims set's
 * length follows from the version's. */
#ifndef TFW_ALIAS_V3_TAG_ID
#error "TFW_ALIAS_V3_TAG_ID: the build names the image's reference tag-id"
#endif
#ifndef TFW_ALIAS_V3_SW_VERSION
#error "TFW_ALIAS_V3_SW_VERSION: the build names the image's software version"
#endif
#define TFW_ALIAS_V3_SW_VERSION_LEN (sizeof TFW_ALIAS_V3_SW_VERSION - 1u)

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_V3_LEN(1u, 0u, TFW_ALIAS_V3_SW_VERSION_LEN)
#define TFW_ALIAS_TBS_PREFIX_LEN   266u
#define TFW_ALIAS_SOFT_PREFIX_LEN  45u
#define TFW_ALIAS_TBS_OFF_UCCS_EXT 243u
#define TFW_ALIAS_TBS_UCCS_EXT_LEN 23u
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       8u
#define TFW_ALIAS_SOFT_CERT_STEPS  10u

/* The layer set: 1, "fw" and "app". */
#define TFW_ALIAS_V3_LAYER_APP     1u

/* The extensions [3] and the SEQUENCE OF Extension pass 255 bytes: each head
 * is the tag, 0x82 and two length bytes. */
#define TFW_ALIAS_V3_EXTS_HEAD_LEN 4u
#define TFW_ALIAS_V3_EXTS_HEAD(tag, n) \
    (tag), 0x82, (uint8_t)((n) >> 8), (uint8_t)((n) & 0xFFu)

/* The possession CSR's Extensions and their SET OF: the 82 form. */
#define TFW_ALIAS_CSR_EXTS_HDR_LEN 4u
#define TFW_ALIAS_CSR_DER_LEN(n)   0x82, (uint8_t)((n) >> 8), (uint8_t)((n) & 0xFFu)
#define TFW_ALIAS_CSR_CRI_LEN      (216u + TFW_ALIAS_CLAIMS_LEN)

#endif
