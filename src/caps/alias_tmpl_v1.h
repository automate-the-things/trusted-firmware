/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_ALIAS_TMPL_V1_H
#define TFW_CAPS_ALIAS_TMPL_V1_H

/*
 * Version 1's numbers, read by alias_tmpl.h through TFW_ALIAS_TMPL_HEADER and
 * by nothing else. alias_tmpl_v1.c asserts each against its bytes; what each
 * one is, is in alias_tmpl.h.
 */

#include <stdint.h>
#include "uccs.h"

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_LEN
/* One step copies the claims set: it is under 256 bytes. */
#define TFW_ALIAS_CLAIMS_STEPS \
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_UCCS, 0u, TFW_ALIAS_CLAIMS_LEN }
#define TFW_ALIAS_TBS_PREFIX_LEN   264u
#define TFW_ALIAS_SOFT_PREFIX_LEN  43u
#define TFW_ALIAS_TBS_OFF_UCCS_EXT 241u
#define TFW_ALIAS_TBS_UCCS_EXT_LEN 23u
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       8u
#define TFW_ALIAS_SOFT_CERT_STEPS  10u

/* The possession CSR's Extensions SEQUENCE and the SET OF around it stay under
 * 256 bytes of content: each header is a tag, 0x81 and one length byte. */
#define TFW_ALIAS_CSR_EXTS_HDR_LEN 3u
#define TFW_ALIAS_CSR_DER_LEN(n)   0x81, (uint8_t)((n) & 0xFFu)
#define TFW_ALIAS_CSR_CRI_LEN      365u

#endif
