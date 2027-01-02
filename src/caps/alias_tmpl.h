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
 * alias_tmpl_v1.c, the claims set of src/caps/uccs.c; alias_tmpl_v2.c, the
 * claims set of src/caps/uccs_v2.c with the A6 record's digest in submods; or
 * alias_tmpl_v3.c, the claims set of src/caps/uccs_v3.c with one evidence file
 * per layer. The makefile that links one names its numbers' header in
 * TFW_ALIAS_TMPL_HEADER, as it names the board's in TFW_BOARD_HEADER:
 *
 *   alias_tmpl_v1.h          version 1, the default in include/tfw/config.h
 *   alias_tmpl_v2.h          version 2
 *   alias_tmpl_v3.h          version 3, the "fw" layer alone
 *   alias_tmpl_v3_app.h      version 3, "fw" and "app"
 *   alias_tmpl_v3_hsm.h      version 3, "fw" and the security-event record
 *   alias_tmpl_v3_app_hsm.h  version 3, "fw", "app" and the security-event
 *                            record
 *
 * File selection only; no preprocessor conditional picks a version
 * (lint-conditionals).
 */

#include <stdint.h>
#include "tfw/config.h"
#include "tfw/progmem.h"
#include "tfw/status.h"
#include "tmpl.h"
#include "../core/writer.h"

/* The version's numbers: TFW_ALIAS_CLAIMS_LEN, the claims set's length and the
 * hole the templates leave for it; TFW_ALIAS_TBS_PREFIX_LEN and
 * TFW_ALIAS_SOFT_PREFIX_LEN, the prefixes' lengths; TFW_ALIAS_TBS_OFF_UCCS_EXT
 * and TFW_ALIAS_TBS_UCCS_EXT_LEN, the evidence Extension up to the claims set,
 * the span the possession CSR reads verbatim; TFW_ALIAS_CLAIMS_OFF_UEID and
 * TFW_ALIAS_CLAIMS_UEID_LEN, where the UEID bstr's bytes sit in the claims set,
 * which the CSR's PermanentIdentifier spells in hex; and the CSR's Extensions header
 * form (TFW_ALIAS_CSR_EXTS_HDR_LEN, TFW_ALIAS_CSR_DER_LEN) and its
 * CertificationRequestInfo length (TFW_ALIAS_CSR_CRI_LEN); and the step tables'
 * counts, TFW_ALIAS_CERT_STEPS and TFW_ALIAS_SOFT_CERT_STEPS, the certificate's,
 * whose last step is Certificate.signatureAlgorithm and is read only by the
 * windowing pass; and TFW_ALIAS_CLAIMS_STEPS, the step initializers that copy
 * the claims set out of RAM, one under 256 bytes, two in version 3, whose set
 * may pass 255 while a step counts its bytes in 8 bits (tmpl.h). Literals, asserted in the template file against the bytes.
 * A version that changes any of them changes its own header, never this one. */
#include TFW_ALIAS_TMPL_HEADER

/* The TBSCertificate the prefix heads, for the element root and for the
 * software root, whose DiceTcbInfo is one byte longer. */
#define TFW_ALIAS_TBS_LEN        ((uint16_t)(TFW_ALIAS_TBS_PREFIX_LEN + TFW_ALIAS_CLAIMS_LEN))
#define TFW_ALIAS_SOFT_TBS_LEN   ((uint16_t)(TFW_ALIAS_TBS_LEN + 1u))


/* The signature AlgorithmIdentifier inside the TBS, which the certificate
 * repeats after it. */
#define TFW_ALIAS_TBS_OFF_SIG_ALG 19u
#define TFW_ALIAS_SIG_ALG_LEN     12u

/* Unsized, so a template file that defines a prefix with [] takes its size
 * from its own initializer and asserts it against the length above: a short
 * initializer is a compile error, not a zero-filled tail. */
extern const uint8_t tfw_alias_tmpl_prefix[] TFW_PROGMEM;
extern const uint8_t tfw_alias_tmpl_soft_prefix[] TFW_PROGMEM;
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

/*
 * The mint's one read of the measurement: writes the 32 bytes the measurements
 * claim carries (tfw_attest_measurement's: the application's evidence, else
 * the firmware's hash) to out, and keeps from the same read whatever layers
 * this version binds. Version 3 keeps the "fw" layer, the "app" layer (32
 * zero bytes when the application supplies no evidence) and hwmodel; versions
 * 1 and 2 keep nothing, so their images spend no RAM on them.
 */
void tfw_alias_tmpl_measure(uint8_t out[32]);

/* Points p's layer_fw, layer_app and hwmodel at what the last
 * tfw_alias_tmpl_measure kept; NULL on versions 1 and 2, which never read
 * them. layer_s is NULL on every version. The caller checks first that a mint
 * stands behind the request. */
void tfw_alias_tmpl_layers(struct tfw_alias_parts *p);

/* Clears what tfw_alias_tmpl_measure kept (tfw_alias_reset_state). */
void tfw_alias_tmpl_reset(void);

/* Encodes the claims set from p into out, which has room for cap bytes; its
 * length in *len: exactly TFW_ALIAS_CLAIMS_LEN bytes, or a status. The length
 * is 16 bits: version 3's set may pass 255 bytes (claims-layout ADR decision
 * 4); versions 1 and 2 never do. */
tfw_status_t tfw_alias_tmpl_claims(uint8_t *out, uint16_t cap, uint16_t *len,
                                   const struct tfw_alias_parts *p);

#endif
