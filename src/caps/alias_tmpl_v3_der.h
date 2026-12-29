/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_ALIAS_TMPL_V3_DER_H
#define TFW_ALIAS_TMPL_V3_DER_H

/*
 * The DER heads around version 3's claims set, for every layer set. Their
 * forms follow from the claims set's length, which follows from the software
 * version, so the build computes them (scripts/ref_coswid.py der_forms) into
 * alias_v3_layout.h and the layer set's header names its own as TFW_ALIAS_V3_F_*:
 * 1 is the 81 form (tag, 81, one length byte), 2 the 82 form (tag, 82, two).
 * The claims set's own OCTET STRING head is one of them, F_CLAIMS: the
 * claims-layout ADR (decision 4, owner ruling 2040) widens the set's length
 * to 16 bits, and a version up to 255 bytes long takes the set to 467, or to
 * 510 with the security-event record's digest.
 * alias_tmpl_v3.c asserts each form against the length it heads, so a header
 * that disagrees with the lengths does not compile. Every number below that
 * the heads move is computed here from the forms.
 */

#include <stdint.h>

#define TFW_ALIAS_V3_HEAD_LEN(f) (2u + (unsigned)(f))

/* One head in form f, a literal 1 or 2 (pasted, so no #if picks it). */
#define TFW_ALIAS_V3_DER_HEAD(f, tag, n)  TFW_ALIAS_V3_DER_HEAD_(f, tag, n)
#define TFW_ALIAS_V3_DER_HEAD_(f, tag, n) TFW_ALIAS_V3_DER_HEAD_##f(tag, n)
#define TFW_ALIAS_V3_DER_HEAD_1(tag, n)   (tag), 0x81, (uint8_t)((n) & 0xFFu)
#define TFW_ALIAS_V3_DER_HEAD_2(tag, n) \
    (tag), 0x82, (uint8_t)((n) >> 8), (uint8_t)((n) & 0xFFu)

/* The extensions [3] and the SEQUENCE OF Extension. */
#define TFW_ALIAS_V3_EXTS_HEADS_LEN \
    (TFW_ALIAS_V3_HEAD_LEN(TFW_ALIAS_V3_F_EXTS_TAG) + TFW_ALIAS_V3_HEAD_LEN(TFW_ALIAS_V3_F_EXTS_SEQ))

/* The evidence Extension down to the claims set: its head, the OID (8), the
 * critical flag (3), extnValue's head, UccsEvidence's, then the claims'
 * OCTET STRING's. */
#define TFW_ALIAS_TBS_UCCS_EXT_LEN                                             \
    (11u + TFW_ALIAS_V3_HEAD_LEN(TFW_ALIAS_V3_F_EVID_EXT)                     \
         + TFW_ALIAS_V3_HEAD_LEN(TFW_ALIAS_V3_F_CLAIMS)                       \
         + TFW_ALIAS_V3_HEAD_LEN(TFW_ALIAS_V3_F_EVID_OCT)                     \
         + TFW_ALIAS_V3_HEAD_LEN(TFW_ALIAS_V3_F_UCCS))

/* Version 1's 203 bytes up to the extensions, their two heads, the
 * DiceTcbInfo Extension (32), then the evidence Extension. */
#define TFW_ALIAS_TBS_OFF_UCCS_EXT (235u + TFW_ALIAS_V3_EXTS_HEADS_LEN)
#define TFW_ALIAS_TBS_PREFIX_LEN   (TFW_ALIAS_TBS_OFF_UCCS_EXT + TFW_ALIAS_TBS_UCCS_EXT_LEN)

/* The software root's: its TBS head (4), the two heads, its DiceTcbInfo
 * Extension (33). */
#define TFW_ALIAS_SOFT_PREFIX_LEN  (4u + TFW_ALIAS_V3_EXTS_HEADS_LEN + 33u)

/* The possession CSR's Extensions and their SET OF pass 255 bytes of content
 * in every set: each header is a tag, 0x82 and two length bytes. The CRI
 * carries the evidence Extension's header and the claims set as they are. */
#define TFW_ALIAS_CSR_EXTS_HDR_LEN 4u
#define TFW_ALIAS_CSR_DER_LEN(n)   0x82, (uint8_t)((n) >> 8), (uint8_t)((n) & 0xFFu)
#define TFW_ALIAS_CSR_CRI_LEN      (193u + TFW_ALIAS_TBS_UCCS_EXT_LEN + TFW_ALIAS_CLAIMS_LEN)

/* The claims set is copied in two steps, since a step counts its bytes in 8
 * bits (tmpl.h): its first 255 bytes, or all of a shorter set, then the rest,
 * an empty step for a set under 256. Two cover the longest set, 510 bytes;
 * alias_tmpl_v3.c asserts it. */
#define TFW_ALIAS_V3_CLAIMS_N0 \
    (TFW_ALIAS_CLAIMS_LEN > 0xFFu ? 0xFFu : TFW_ALIAS_CLAIMS_LEN)
#define TFW_ALIAS_V3_CLAIMS_N1 (TFW_ALIAS_CLAIMS_LEN - TFW_ALIAS_V3_CLAIMS_N0)
#define TFW_ALIAS_CLAIMS_STEPS                                                 \
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_UCCS, 0u, TFW_ALIAS_V3_CLAIMS_N0 },         \
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_UCCS, TFW_ALIAS_V3_CLAIMS_N0, TFW_ALIAS_V3_CLAIMS_N1 }

#endif
