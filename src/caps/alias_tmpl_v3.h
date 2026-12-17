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
 * The claims set (175 bytes with a five-character version) keeps every
 * length above it in the 81 form, as version 1's 151 does: the prefix is version 1's 264 bytes. The CSR's
 * Extensions pass 255 and take the 82 form, as version 2's do.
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

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_V3_LEN(0u, 0u, TFW_ALIAS_V3_SW_VERSION_LEN)
#define TFW_ALIAS_TBS_PREFIX_LEN   264u
#define TFW_ALIAS_SOFT_PREFIX_LEN  43u
#define TFW_ALIAS_TBS_OFF_UCCS_EXT 241u
#define TFW_ALIAS_TBS_UCCS_EXT_LEN 23u
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       8u
#define TFW_ALIAS_SOFT_CERT_STEPS  10u

/* The layer set: 0, "fw" only. alias_tmpl_v3.c passes the application's
 * layer to the encoder only where this is 1. */
#define TFW_ALIAS_V3_LAYER_APP     0u

/* The extensions [3] and the SEQUENCE OF Extension around the evidence stay
 * under 256 bytes: each head is the tag, 0x81 and one length byte. */
#define TFW_ALIAS_V3_EXTS_HEAD_LEN 3u
#define TFW_ALIAS_V3_EXTS_HEAD(tag, n) (tag), 0x81, (uint8_t)((n) & 0xFFu)

/* The possession CSR's Extensions SEQUENCE and the SET OF around it pass 255
 * bytes of content: each header is a tag, 0x82 and two length bytes. */
#define TFW_ALIAS_CSR_EXTS_HDR_LEN 4u
#define TFW_ALIAS_CSR_DER_LEN(n)   0x82, (uint8_t)((n) >> 8), (uint8_t)((n) & 0xFFu)
#define TFW_ALIAS_CSR_CRI_LEN      (216u + TFW_ALIAS_CLAIMS_LEN)

#endif
