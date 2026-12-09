/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_UCCS_H
#define TFW_CAPS_UCCS_H

#include <stdint.h>
#include "tfw/status.h"
#include "../core/writer.h"

/*
 * The exact size of the claims set this encoder emits, in bytes.
 *
 * It is a CONSTANT, not a bound, and that is what makes the certificate
 * template possible: every claim carries a fixed-width value, so the DER
 * length fields around the extension can be baked into flash instead of
 * computed. A change here moves the template with it, and both are pinned by
 * vectors so neither can move quietly.
 */
#define TFW_UCCS_LEN 151u

/* The evidence CoSWID nested inside the measurements claim. Its length is a
 * field of the claims set -- the byte string that carries it is headed with
 * this number -- so it has to be known before the CoSWID is emitted, which is
 * why it is a constant here rather than something the encoder discovers. */
#define TFW_UCCS_COSWID_LEN 84u

/* The UEID: the ueid claim's value, RFC 9711's type byte and then the 16-byte
 * DeviceID. Everything before it in the claims set is fixed width, so it sits
 * at a fixed offset, and the possession CSR names the device by hexing these
 * bytes where they lie -- one encoding of the device's identity, read by both
 * documents, rather than a second that could drift from it. */
#define TFW_UCCS_UEID_LEN 17u
#define TFW_UCCS_OFF_UEID 40u

/*
 * Encodes the claims set into w.
 *
 * nonce_len is taken rather than assumed so a caller cannot hand over a short
 * buffer and get a claims set that reads past it. RFC 9711 permits 8..64 bytes;
 * this encoder accepts exactly TFW_ALIAS_NONCE_LEN, because a variable-width
 * nonce is a variable-width claims set and the template has no room to move.
 *
 * TFW_ALIAS_NONCE_LEN is 32 and is NOT the evidence frame's 16-byte nonce. See
 * the note beside it in include/tfw/protocol.h: one is enrolment, the other is
 * runtime freshness, and merging them would either truncate an ACME challenge
 * or widen a frame every deployed host parses at a fixed offset.
 *
 * Returns TFW_ERR_RANGE for a nonce of any other length and TFW_ERR_TOO_LONG if
 * the writer could not take all TFW_UCCS_LEN bytes. Nothing partial is ever
 * reported as success: the writer's overflow is sticky and is asked once, at
 * the end.
 */
tfw_status_t tfw_uccs_encode(tfw_writer_t *w,
                           const uint8_t *nonce, uint8_t nonce_len,
                           const uint8_t *ueid,
                           const uint8_t *fw_hash);

#if defined(TFW_FEATURE_HSM) && TFW_FEATURE_HSM
#include "../core/hsm_digest.h"

/*
 * The version-2 claims set (#283): version 1's claims plus eat_profile (RFC
 * 9711 section 4.3.2, key 265) and submods (section 4.2.18, key 266) holding
 * the A6 record's Detached Submodule Digest under "a6". Version 1 has no
 * eat_profile; a verifier tells the two apart by key 265 and its value.
 *
 * The eat_profile URI's last character is this version, so the define and the
 * URI move together. The length is a CONSTANT like TFW_UCCS_LEN, and it must
 * stay at or under 255: the writer's cap is a uint8_t.
 */
#define TFW_UCCS_VERSION 2u
#define TFW_UCCS_V2_LEN 252u

/*
 * Encodes the version-2 claims set into w. nonce, ueid and fw_hash as
 * tfw_uccs_encode, same errors (TFW_ERR_RANGE, TFW_ERR_TOO_LONG).
 *
 * dsd is copied verbatim, never re-hashed here, and nothing is kept between
 * calls: the caller takes it fresh, per the owner (Tenant Agent 20:40Z, item
 * 388 c): "issue 283: take the digest at each attestation certificate request,
 * and the template may grow as long as it carries a version." The request is
 * ATTEST_CERT, the one that mints the certificate.
 */
tfw_status_t tfw_uccs_encode_v2(tfw_writer_t *w,
                                const uint8_t *nonce, uint8_t nonce_len,
                                const uint8_t *ueid,
                                const uint8_t *fw_hash,
                                const uint8_t dsd[TFW_HSM_DSD_LEN]);
#endif /* TFW_FEATURE_HSM */

#endif /* TFW_CAPS_UCCS_H */
