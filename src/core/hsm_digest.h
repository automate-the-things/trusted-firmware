/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * A6, the record as evidence (row device-security-event-evidence, #283): the
 * record encodes as go-xkms's security-event Claims-Set and yields its SHA-256
 * Detached Submodule Digest. The bytes are go-xkms's, not this project's:
 * pkg/attestation/securityevent at v0.65.0-alpha (go-xkms #2204), claims.go
 * (ClaimKey, Encode) and digest.go (DetachedDigest):
 *
 *   {-71765: {1: count, 2: dropped, 3: [{1: at, 2: kind, 3: what, 4: result}, ...]}}
 *
 * in RFC 8949 section 4.2.1 core deterministic encoding (integer keys in
 * order, every value an unsigned integer in its shortest form), and the
 * digest the CBOR array [-16, bstr(SHA-256 of those bytes)]. An entry's
 * `spare` is never encoded. No command calls these yet.
 */
#ifndef TFW_CORE_HSM_DIGEST_H
#define TFW_CORE_HSM_DIGEST_H

#include <stdint.h>

#include "tfw/status.h"
#include "hsm_record.h"

/* The longest Claims-Set: the top map 1, its key -71765 5 (3A 00 01 18 54),
 * the record map 1, key 1 + count <= 2, key 1 + dropped <= 3, key 1 + the
 * array header <= 2: 17; then each of 32 entries at most 16 (map 1, four
 * keys 4, `at` <= 5, kind, what and result <= 2 each). 17 + 32 * 16. */
#define TFW_HSM_CLAIMS_MAX 529u
_Static_assert(TFW_HSM_RECORD_MAX == 32u, "TFW_HSM_CLAIMS_MAX counts 32 entries");

/* 82 2F 58 20 and the 32 digest bytes: array(2), -16 (COSE SHA-256), bstr(32). */
#define TFW_HSM_DSD_LEN 36u

/* The record's Claims-Set into `out`, its length in *len. TFW_ERR_RANGE when
 * `cap` is short (nothing written, *len untouched); tfw_hsm_record_read's
 * error passed through. */
tfw_status_t tfw_hsm_claims_encode(uint8_t *out, uint16_t cap, uint16_t *len);

/* The Detached Submodule Digest of the record's Claims-Set. The encoder's
 * error passed through, `out` untouched on error. */
tfw_status_t tfw_hsm_claims_dsd(uint8_t out[TFW_HSM_DSD_LEN]);

#endif
