/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_ALIAS_TMPL_V2_H
#define TFW_CAPS_ALIAS_TMPL_V2_H

/*
 * Version 2's numbers, read by alias_tmpl.h through TFW_ALIAS_TMPL_HEADER when
 * the makefile links alias_tmpl_v2.c, and by nothing else. alias_tmpl_v2.c
 * asserts each against its bytes; what each one is, is in alias_tmpl.h.
 *
 * The claims set grows from 151 to 252 bytes, so every DER length above it
 * that crosses 255 moves from the 81 to the 82 form: the evidence Extension's
 * header is two bytes longer than version 1's, the TBS prefix four.
 */

#include <stdint.h>
#include "uccs_v2.h"

#define TFW_ALIAS_CLAIMS_LEN       TFW_UCCS_V2_LEN
/* One step copies the claims set: it is under 256 bytes. */
#define TFW_ALIAS_CLAIMS_STEPS \
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_UCCS, 0u, TFW_ALIAS_CLAIMS_LEN }
#define TFW_ALIAS_TBS_PREFIX_LEN   268u
#define TFW_ALIAS_SOFT_PREFIX_LEN  45u
#define TFW_ALIAS_TBS_OFF_UCCS_EXT 243u
#define TFW_ALIAS_TBS_UCCS_EXT_LEN 25u
#define TFW_ALIAS_CLAIMS_OFF_UEID  40u
#define TFW_ALIAS_CLAIMS_UEID_LEN  17u
#define TFW_ALIAS_CERT_STEPS       8u
#define TFW_ALIAS_SOFT_CERT_STEPS  10u

/* The possession CSR's Extensions SEQUENCE and the SET OF around it pass 255
 * bytes of content: each header is a tag, 0x82 and two length bytes. */
#define TFW_ALIAS_CSR_EXTS_HDR_LEN 4u
#define TFW_ALIAS_CSR_DER_LEN(n)   0x82, (uint8_t)((n) >> 8), (uint8_t)((n) & 0xFFu)
#define TFW_ALIAS_CSR_CRI_LEN      470u

#endif
