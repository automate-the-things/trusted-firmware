/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The version-2 UCCS claims set (#283), over uccs.c's encoder pieces. Linked
 * only into TFW_FEATURE_HSM images: the A6 record it digests exists nowhere
 * else.
 */

#include "uccs_v2.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"

/* CBOR major types, RFC 8949 section 3.1, the three this file writes. */
#define MT_UINT 0u
#define MT_TSTR 3u
#define MT_MAP  5u

/* RFC 9711: eat_profile (section 4.3.2) and submods (section 4.2.18). */
#define CLAIM_EAT_PROFILE 265u
#define CLAIM_SUBMODS     266u

/* The eat_profile URI without its last character, which is the version digit
 * written from TFW_UCCS_VERSION, so the URI cannot name another version. */
static const uint8_t PROFILE_PREFIX[] TFW_PROGMEM = {
    'h', 't', 't', 'p', 's', ':', '/', '/',
    'g', 'i', 't', 'h', 'u', 'b', '.', 'c', 'o', 'm', '/',
    'j', 'e', 'r', 'e', 'm', 'y', 'h', 'a', 'h', 'n', '/',
    't', 'r', 'u', 's', 't', 'e', 'd', '-', 'f', 'i', 'r', 'm', 'w', 'a', 'r', 'e', '/',
    'u', 'c', 'c', 's', '/',
};
#define PROFILE_URI_LEN ((uint8_t)(sizeof PROFILE_PREFIX + 1u))
_Static_assert(TFW_UCCS_VERSION < 10u, "the eat_profile URI ends in one version digit");

/* The submodule's name. go-xkms securityevent leaves it to the device side
 * (doc.go); "a6" is this repository's choice, after the record it digests. */
static const uint8_t SUBMOD_A6[2] TFW_PROGMEM = { 'a', '6' };

/* Map head; nonce and ueid; eat_profile; submods; measurements, version 1's
 * tail from the UEID's end. Every head is the short form its value needs. */
#define V2_HEAD_LEN    (1u + (1u + 2u + TFW_ALIAS_NONCE_LEN) + (3u + 1u + TFW_UCCS_UEID_LEN))
#define V2_PROFILE_LEN (3u + 2u + sizeof PROFILE_PREFIX + 1u)
#define V2_SUBMODS_LEN (3u + 1u + 1u + sizeof SUBMOD_A6 + TFW_HSM_DSD_LEN)
#define V2_MEAS_LEN    (TFW_UCCS_LEN - (TFW_UCCS_OFF_UEID + TFW_UCCS_UEID_LEN))
_Static_assert(V2_HEAD_LEN == TFW_UCCS_V2_OFF_UEID + TFW_UCCS_UEID_LEN,
               "version 2 moved the UEID the possession CSR reads");
_Static_assert(TFW_UCCS_V2_LEN == V2_HEAD_LEN + V2_PROFILE_LEN + V2_SUBMODS_LEN + V2_MEAS_LEN,
               "the version-2 claims set length and its parts disagree");
_Static_assert(TFW_UCCS_V2_LEN <= 255u, "the writer's cap is a uint8_t");

tfw_status_t tfw_uccs_encode_v2(tfw_writer_t *w,
                                const uint8_t *nonce, uint8_t nonce_len,
                                const uint8_t *ueid,
                                const uint8_t *fw_hash,
                                const uint8_t dsd[TFW_HSM_DSD_LEN])
{
    uint8_t i;

    if (nonce_len != TFW_ALIAS_NONCE_LEN) {
        return TFW_ERR_RANGE;
    }

    tfw_uccs_head(w, MT_MAP, 5u);
    tfw_uccs_nonce_ueid(w, nonce, ueid);

    tfw_uccs_head(w, MT_UINT, CLAIM_EAT_PROFILE);
    tfw_uccs_head(w, MT_TSTR, PROFILE_URI_LEN);
    for (i = 0u; i < (uint8_t)sizeof PROFILE_PREFIX; i++) {
        tfw_write_u8(w, tfw_pgm_u8(&PROFILE_PREFIX[i]));
    }
    tfw_write_u8(w, (uint8_t)('0' + TFW_UCCS_VERSION));

    tfw_uccs_head(w, MT_UINT, CLAIM_SUBMODS);

    /* submods = { "a6": Detached-Submodule-Digest }. dsd is copied as handed
     * over: the caller takes it fresh per ATTEST_CERT (owner, item 388 c). */
    tfw_uccs_head(w, MT_MAP, 1u);
    tfw_uccs_str_pgm(w, MT_TSTR, SUBMOD_A6, (uint8_t)sizeof SUBMOD_A6);
    tfw_write_blob(w, dsd, TFW_HSM_DSD_LEN);

    tfw_uccs_measurements(w, fw_hash);

    if (!tfw_writer_ok(w)) {
        return TFW_ERR_TOO_LONG;
    }
    return TFW_OK;
}
