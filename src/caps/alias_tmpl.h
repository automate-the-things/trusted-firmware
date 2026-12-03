/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_ALIAS_TMPL_H
#define TFW_CAPS_ALIAS_TMPL_H

/*
 * The claims-set version of the alias certificate, behind one seam.
 *
 * alias.c builds the certificate and csr.c the possession CSR; neither knows
 * which claims set the image carries. What they read of it is here: the TBS
 * prefix, the two step tables that walk it (the element root's and the software
 * root's), the spans another document copies out of it, the claims set's
 * length, and two functions -- one the mint calls to capture whatever that
 * version binds, one that encodes the claims set.
 *
 * Exactly one file defines it, chosen by mk/firmware.mk and mk/host.mk:
 * alias_tmpl_v1.c, the claims set of src/caps/uccs.c. File selection only; no
 * preprocessor conditional picks a version (lint-conditionals).
 */

#include <stdint.h>
#include "tfw/progmem.h"
#include "tfw/status.h"
#include "tmpl.h"
#include "uccs.h"
#include "../core/writer.h"

/* The claims set's length: the tail of the TBS and the hole the templates
 * leave for it. */
#define TFW_ALIAS_CLAIMS_LEN TFW_UCCS_LEN

/* The TBS prefix, everything up to the claims set, and the TBSCertificate it
 * heads, for the element root and for the software root, whose DiceTcbInfo is
 * one byte longer. */
#define TFW_ALIAS_TBS_PREFIX_LEN 249u
#define TFW_ALIAS_TBS_LEN        ((uint16_t)(TFW_ALIAS_TBS_PREFIX_LEN + TFW_ALIAS_CLAIMS_LEN))
#define TFW_ALIAS_SOFT_TBS_LEN   ((uint16_t)(TFW_ALIAS_TBS_LEN + 1u))
#define TFW_ALIAS_SOFT_PREFIX_LEN 28u

/* The signature AlgorithmIdentifier inside the TBS, which the certificate
 * repeats after it. */
#define TFW_ALIAS_TBS_OFF_SIG_ALG 19u
#define TFW_ALIAS_SIG_ALG_LEN     12u

/* The evidence Extension up to the claims set: the span the possession CSR
 * reads verbatim. Literals, asserted in the template file against the bytes. */
#define TFW_ALIAS_TBS_OFF_UCCS_EXT 226u
#define TFW_ALIAS_TBS_UCCS_EXT_LEN  23u

/* Step counts: the certificate's, whose last step is Certificate.
 * signatureAlgorithm and is read only by the windowing pass. */
#define TFW_ALIAS_CERT_STEPS      8u
#define TFW_ALIAS_SOFT_CERT_STEPS 10u

extern const uint8_t tfw_alias_tmpl_prefix[TFW_ALIAS_TBS_PREFIX_LEN] TFW_PROGMEM;
extern const uint8_t tfw_alias_tmpl_soft_prefix[TFW_ALIAS_SOFT_PREFIX_LEN] TFW_PROGMEM;
extern const tfw_tmpl_step_t tfw_alias_tmpl_steps[TFW_ALIAS_CERT_STEPS] TFW_PROGMEM;
extern const tfw_tmpl_step_t tfw_alias_tmpl_soft_steps[TFW_ALIAS_SOFT_CERT_STEPS] TFW_PROGMEM;

struct tfw_alias_parts;

/*
 * Captures, once per mint, whatever this version binds beyond the parts: the
 * mint calls it after the measurement and before the TBS digest, and refuses
 * with its status. A page request and ATTEST_CSR re-encode from what it kept
 * and never call it. Version 1 binds nothing more and returns TFW_OK.
 */
tfw_status_t tfw_alias_tmpl_take(void);

/* Encodes the claims set from p into w: exactly TFW_ALIAS_CLAIMS_LEN bytes, or
 * a status. */
tfw_status_t tfw_alias_tmpl_claims(tfw_writer_t *w,
                                   const struct tfw_alias_parts *p);

#endif
