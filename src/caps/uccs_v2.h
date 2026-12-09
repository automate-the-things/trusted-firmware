/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_UCCS_V2_H
#define TFW_CAPS_UCCS_V2_H

#include <stdint.h>
#include "tfw/status.h"
#include "uccs.h"
#include "../core/hsm_digest.h"

/*
 * The version-2 claims set (#283): version 1's claims plus eat_profile (RFC
 * 9711 section 4.3.2, key 265) and submods (section 4.2.18, key 266) holding
 * the A6 record's Detached Submodule Digest under "a6". Version 1 has no
 * eat_profile; a verifier tells the two apart by key 265 and its value.
 *
 * It is its own translation unit, linked only into TFW_FEATURE_HSM images,
 * so an image without the record carries none of it (no preprocessor
 * conditional in src/, lint-conditionals).
 *
 * The eat_profile URI's last character is this version, so the define and the
 * URI move together. The length is a CONSTANT like TFW_UCCS_LEN, and it must
 * stay at or under 255: the writer's cap is a uint8_t.
 */
#define TFW_UCCS_VERSION 2u
#define TFW_UCCS_V2_LEN 252u
/* The UEID bstr's bytes: after the map head (A5, one byte like version 1's
 * A3), the nonce pair and the UEID's key and bstr head. */
#define TFW_UCCS_V2_OFF_UEID 40u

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

#endif /* TFW_CAPS_UCCS_V2_H */
