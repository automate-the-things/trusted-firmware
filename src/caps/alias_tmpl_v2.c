/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Version 2 of the alias certificate's claims set: the template of an image
 * that keeps the A6 security-event record (#283, owner item 181 (b)). Its tail
 * is the claims set of src/caps/uccs_v2.c, whose submods carries the record's
 * Detached Submodule Digest, taken once per mint.
 *
 * It is a second template, not version 1 with patched lengths: the claims set
 * grows from 151 to 252 bytes, so every DER length above it that crosses 255
 * moves from the 81 to the 82 form, the evidence Extension's header grows from
 * 23 to 25 bytes and the prefix from 264 to 268. Everything before the
 * extensions is version 1's byte for byte; why a template at all, and what
 * each hole is, is in alias.c's header comment and alias_tmpl_v1.c. The pinned
 * vectors in test/unit/test_alias_v2.c and test_csr_v2.c hold the bytes still.
 */

#include <stddef.h>
#include <string.h>

#include "alias.h"
#include "alias_tmpl.h"
#include "attest.h"
#include "tmpl.h"
#include "uccs_v2.h"
#include "../core/hsm_digest.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"

/* Offsets of the two holes inside the prefix: version 1's, since nothing
 * before the extensions moved. Literals, checked by the vectors. */
#define TBS_OFF_SERIAL 11u
#define TBS_OFF_SPKI  139u

/*
 * The TBSCertificate prefix, read against RFC 5280 section 4.1. Up to the
 * extensions it is alias_tmpl_v1.c's but for the TBS length; the extensions
 * are the same two, with the evidence Extension's lengths in the 82 form:
 *   30 82 01 11               Extension, 273 bytes
 *   06 06 67 81 05 05 04 06   tcg-dice-UCCS-evidence, 2.23.133.5.4.6
 *   01 01 FF                  critical
 *   04 82 01 02               extnValue OCTET STRING, 258 bytes, wrapping
 *   30 81 FF                    UccsEvidence ::= SEQUENCE {
 *   04 81 FC                      uccs OCTET STRING }  -- THE HOLE, 252
 */
const uint8_t tfw_alias_tmpl_prefix[] TFW_PROGMEM = {
    /* TBSCertificate SEQUENCE, 0x0204 = 516 bytes of content */
    0x30, 0x82, 0x02, 0x04,
    /* version [0] EXPLICIT INTEGER 2 -- v3 */
    0xA0, 0x03, 0x02, 0x01, 0x02,
    /* serialNumber INTEGER, 8 bytes. THE HOLE. */
    0x02, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* signature AlgorithmIdentifier: ecdsa-with-SHA256, 1.2.840.10045.4.3.2 */
    0x30, 0x0A, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02,
    /* issuer RDNSequence: CN=tfw DeviceID */
    0x30, 0x17, 0x31, 0x15, 0x30, 0x13, 0x06, 0x03, 0x55, 0x04, 0x03, 0x13,
    0x0C, 0x74, 0x66, 0x77, 0x20, 0x44, 0x65, 0x76, 0x69, 0x63, 0x65, 0x49,
    0x44,
    /* validity: 20200101000000Z to 99991231235959Z. No part has a clock;
     * freshness is the nonce, always. */
    0x30, 0x20, 0x17, 0x0D, 0x32, 0x30, 0x30, 0x31, 0x30, 0x31, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x30, 0x5A, 0x18, 0x0F, 0x39, 0x39, 0x39, 0x39, 0x31,
    0x32, 0x33, 0x31, 0x32, 0x33, 0x35, 0x39, 0x35, 0x39, 0x5A,
    /* subject RDNSequence: CN=tfw Alias */
    0x30, 0x14, 0x31, 0x12, 0x30, 0x10, 0x06, 0x03, 0x55, 0x04, 0x03, 0x13,
    0x09, 0x74, 0x66, 0x77, 0x20, 0x41, 0x6C, 0x69, 0x61, 0x73,
    /* subjectPublicKeyInfo: id-ecPublicKey, prime256v1, the point. THE HOLE. */
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02,
    0x01, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03,
    0x42, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* extensions [3] EXPLICIT, 313 bytes; SEQUENCE OF Extension, 309 */
    0xA3, 0x82, 0x01, 0x39, 0x30, 0x82, 0x01, 0x35,
    /* DiceTcbInfo, non-critical, flags and vendorInfo: the element root's,
     * version 1's. vendorInfo [8] is the hardware root type, the bytes
     * go-xkms v0.65.0-alpha's RootTypeVendorInfo returns
     * (pkg/attestation/dice/roottype.go): 06 0B 2B 06 01 04 01 81 E5 41 65 18
     * 01, OID 1.3.6.1.4.1.29377.101.24.1. */
    0x30, 0x1E, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x14,
    0x30, 0x12, 0x87, 0x01, 0x00,
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x01,
    /* the evidence Extension, CRITICAL, down to the claims set */
    0x30, 0x82, 0x01, 0x11, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x06,
    0x01, 0x01, 0xFF, 0x04, 0x82, 0x01, 0x02, 0x30, 0x81, 0xFF, 0x04, 0x81,
    0xFC
};

#define TBS_PREFIX_LEN ((uint16_t)sizeof tfw_alias_tmpl_prefix)
#define TBS_LEN        TFW_ALIAS_TBS_LEN

/* Each length the 82 form now carries, from what it encloses: the claims set,
 * UccsEvidence, extnValue, the Extension, the SEQUENCE OF, [3], the TBS. */
#define UCCS_OCT_LEN  (3u + TFW_ALIAS_CLAIMS_LEN)                /* 255 */
#define EVID_OCT_LEN  (3u + UCCS_OCT_LEN)                        /* 258 */
#define EVID_EXT_LEN  (8u + 3u + 4u + EVID_OCT_LEN)              /* 273 */
#define EXTS_SEQ_LEN  (32u + 4u + EVID_EXT_LEN)                  /* 309 */
#define EXTS_TAG_LEN  (4u + EXTS_SEQ_LEN)                        /* 313 */
_Static_assert(TFW_ALIAS_CLAIMS_LEN == TFW_UCCS_V2_LEN,
               "version 2's claims set is uccs_v2.c's");
_Static_assert(TFW_ALIAS_CLAIMS_OFF_UEID == TFW_UCCS_V2_OFF_UEID
                   && TFW_ALIAS_CLAIMS_UEID_LEN == TFW_UCCS_UEID_LEN,
               "the CSR reads version 2's UEID where uccs_v2.c does not put it");
_Static_assert(TFW_ALIAS_CLAIMS_LEN == 0xFCu && UCCS_OCT_LEN == 0xFFu,
               "the claims set's two headers left the 81 form: 04 81 FC, 30 81 FF");
_Static_assert(EVID_OCT_LEN == 0x0102u, "extnValue is not 04 82 01 02");
_Static_assert(EVID_EXT_LEN == 0x0111u, "the evidence Extension is not 30 82 01 11");
_Static_assert(EXTS_SEQ_LEN == 0x0135u, "the SEQUENCE OF is not 30 82 01 35");
_Static_assert(EXTS_TAG_LEN == 0x0139u, "extensions [3] is not A3 82 01 39");
_Static_assert(TBS_LEN - 4u == 0x0204u, "the TBSCertificate is not 30 82 02 04");
_Static_assert(TBS_PREFIX_LEN == 268u, "the TBS template prefix changed size");
/* Declared [] (review round 28, L2): a short initializer would otherwise be
 * zero-filled to the header's length and pass every size check. */
_Static_assert(sizeof tfw_alias_tmpl_prefix == TFW_ALIAS_TBS_PREFIX_LEN,
               "the TBS prefix initializer is not TFW_ALIAS_TBS_PREFIX_LEN bytes");
_Static_assert(TBS_LEN == 520u, "the TBSCertificate changed size");

/* The extensions field's constant part: [3], the SEQUENCE OF, the DiceTcbInfo
 * Extension, then the evidence Extension down to the claims set. */
#define TBS_EXT_HEADER_LEN 65u
_Static_assert(TBS_OFF_SPKI + TFW_ALIAS_POINT_LEN
                   == TBS_PREFIX_LEN - TBS_EXT_HEADER_LEN,
               "the public key hole no longer ends where the extensions begin");
_Static_assert(TFW_ALIAS_TBS_OFF_SPKI_HDR + TFW_ALIAS_TBS_SPKI_HDR_LEN
                   == TBS_OFF_SPKI,
               "the SubjectPublicKeyInfo header no longer ends at the point");
_Static_assert(TFW_ALIAS_TBS_OFF_UCCS_EXT + TFW_ALIAS_TBS_UCCS_EXT_LEN
                   == TBS_PREFIX_LEN,
               "the evidence Extension no longer ends at the claims set");
_Static_assert(TFW_ALIAS_TBS_UCCS_EXT_LEN == 4u + 8u + 3u + 4u + 3u + 3u,
               "the evidence Extension's header is not 25 bytes");

/* The serial number, from the nonce, its leading byte read TFW_TMPL_POS: see
 * alias_tmpl_v1.c. */
#define SERIAL_LEN 8u

#define TBS_OFF_SIG_ALG TFW_ALIAS_TBS_OFF_SIG_ALG
#define SIG_ALG_LEN     TFW_ALIAS_SIG_ALG_LEN
_Static_assert(TBS_OFF_SERIAL + SERIAL_LEN == TBS_OFF_SIG_ALG,
               "the AlgorithmIdentifier no longer follows the serial");

#define S_TBS(k)  ((uint8_t)((k) | TFW_ALIAS_SRC_TBS))

const tfw_tmpl_step_t tfw_alias_tmpl_steps[TFW_ALIAS_CERT_STEPS] TFW_PROGMEM = {
    { S_TBS(TFW_TMPL_PGM), 0u, TBS_OFF_SERIAL },
    { TFW_TMPL_POS | TFW_ALIAS_SRC_NONCE, 0u, 1u },
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_NONCE, 1u, SERIAL_LEN - 1u },
    { S_TBS(TFW_TMPL_PGM), TBS_OFF_SIG_ALG, TBS_OFF_SPKI - TBS_OFF_SIG_ALG },
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_PUBKEY, 0u, TFW_ALIAS_POINT_LEN },
    { S_TBS(TFW_TMPL_PGM), TBS_OFF_SPKI + TFW_ALIAS_POINT_LEN, TBS_EXT_HEADER_LEN },
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_UCCS, 0u, TFW_ALIAS_CLAIMS_LEN },
    /* Certificate.signatureAlgorithm */
    { S_TBS(TFW_TMPL_PGM), TBS_OFF_SIG_ALG, SIG_ALG_LEN }
};

_Static_assert(sizeof tfw_alias_tmpl_steps / sizeof tfw_alias_tmpl_steps[0]
                   == TFW_ALIAS_CERT_STEPS,
               "the certificate's step count changed");

/*
 * A software root's certificate: notSecure set (87 02 06 40), one byte more
 * than the element's, so the DiceTcbInfo, its OCTET STRING, its Extension, the
 * SEQUENCE OF, [3] and the TBS each grow by one -- the last three in the 82
 * form here. Its vendorInfo is the software root type, the same length as the
 * element's hardware one. These are the only bytes that differ from the TBS
 * prefix.
 */
const uint8_t tfw_alias_tmpl_soft_prefix[] TFW_PROGMEM = {
    0x30, 0x82, 0x02, 0x05,
    0xA3, 0x82, 0x01, 0x3A, 0x30, 0x82, 0x01, 0x36,
    0x30, 0x1F, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x15,
    0x30, 0x13, 0x87, 0x02, 0x06, 0x40,
    /* vendorInfo: RootTypeVendorInfo's software OID, 1.3.6.1.4.1.29377.101.24.2 */
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x02
};

#define SOFT_TBS_HDR_LEN 4u   /* 30 82 hi lo */
#define SOFT_TCB_EXT_LEN 41u  /* [3], SEQUENCE OF, the DiceTcbInfo Extension */
#define SOFT_TBS_LEN     TFW_ALIAS_SOFT_TBS_LEN
_Static_assert(sizeof tfw_alias_tmpl_soft_prefix
                   == SOFT_TBS_HDR_LEN + SOFT_TCB_EXT_LEN,
               "the software root's template changed size");
/* Declared [] (review round 28, L2): a short initializer would otherwise be
 * zero-filled to the header's length and pass every size check. */
_Static_assert(sizeof tfw_alias_tmpl_soft_prefix == TFW_ALIAS_SOFT_PREFIX_LEN,
               "the software root's prefix initializer is not TFW_ALIAS_SOFT_PREFIX_LEN bytes");
_Static_assert(SOFT_TBS_LEN == 521u && SOFT_TBS_LEN - 4u == 0x0205u,
               "the software root's TBS is not 30 82 02 05");
_Static_assert(EXTS_TAG_LEN + 1u == 0x013Au && EXTS_SEQ_LEN + 1u == 0x0136u,
               "the software root's [3] and SEQUENCE OF are not 01 3A and 01 36");
/* The element's counterpart of SOFT_TCB_EXT_LEN is the 40 bytes between the
 * key and the evidence Extension; the software root's replaces exactly those. */
_Static_assert(TBS_OFF_SPKI + TFW_ALIAS_POINT_LEN + SOFT_TCB_EXT_LEN - 1u
                   == TFW_ALIAS_TBS_OFF_UCCS_EXT,
               "the DiceTcbInfo Extension no longer ends at the evidence");

#define S_OWN(k)  ((uint8_t)((k) | TFW_ALIAS_SRC_OWN))

const tfw_tmpl_step_t tfw_alias_tmpl_soft_steps[TFW_ALIAS_SOFT_CERT_STEPS] TFW_PROGMEM = {
    { S_OWN(TFW_TMPL_PGM), 0u, SOFT_TBS_HDR_LEN },
    { S_TBS(TFW_TMPL_PGM), SOFT_TBS_HDR_LEN, TBS_OFF_SERIAL - SOFT_TBS_HDR_LEN },
    { TFW_TMPL_POS | TFW_ALIAS_SRC_NONCE, 0u, 1u },
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_NONCE, 1u, SERIAL_LEN - 1u },
    { S_TBS(TFW_TMPL_PGM), TBS_OFF_SIG_ALG, TBS_OFF_SPKI - TBS_OFF_SIG_ALG },
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_PUBKEY, 0u, TFW_ALIAS_POINT_LEN },
    { S_OWN(TFW_TMPL_PGM), SOFT_TBS_HDR_LEN, SOFT_TCB_EXT_LEN },
    { S_TBS(TFW_TMPL_PGM), TFW_ALIAS_TBS_OFF_UCCS_EXT, TFW_ALIAS_TBS_UCCS_EXT_LEN },
    { TFW_TMPL_RAM | TFW_ALIAS_SRC_UCCS, 0u, TFW_ALIAS_CLAIMS_LEN },
    /* Certificate.signatureAlgorithm */
    { S_TBS(TFW_TMPL_PGM), TBS_OFF_SIG_ALG, SIG_ALG_LEN }
};

_Static_assert(sizeof tfw_alias_tmpl_soft_steps / sizeof tfw_alias_tmpl_soft_steps[0]
                   == TFW_ALIAS_SOFT_CERT_STEPS,
               "the software root's step count changed");

/* The record's digest as the last mint took it. A page request and ATTEST_CSR
 * re-encode the claims set from it, so every byte served for one certificate
 * and the CSR over its nonce state the same record. */
static uint8_t dsd[TFW_HSM_DSD_LEN];

/*
 * The digest, taken afresh at each ATTEST_CERT (owner, item 388 c). The
 * command handler runs this and the engine appends to the record from the
 * main loop's poll, on one thread on every current target, so the record
 * cannot move under the read. A port that ran them apart would need the
 * record's own lock here (docs/plans/283.md, Risks).
 *
 * A record that cannot be read refuses the mint with its status. The digest
 * is taken into a local buffer and copied only on TFW_OK, so a refusal leaves
 * dsd byte for byte as the last mint took it, however far the take got; the
 * mint has already cleared have_cert, so nothing reads it until the next
 * mint takes it afresh.
 */
tfw_status_t tfw_alias_tmpl_take(void)
{
    uint8_t      taken[TFW_HSM_DSD_LEN];
    tfw_status_t st = tfw_hsm_claims_dsd(taken);

    if (st == TFW_OK) {
        memcpy(dsd, taken, sizeof dsd);
    }
    return st;
}

/* The measurement only: version 2 binds no layers, so it keeps none. */
void tfw_alias_tmpl_measure(uint8_t out[32])
{
    tfw_attest_measurement(out);
}

void tfw_alias_tmpl_layers(struct tfw_alias_parts *p)
{
    p->layer_fw  = NULL;
    p->layer_app = NULL;
    p->hwmodel   = NULL;
}

void tfw_alias_tmpl_reset(void)
{
}

tfw_status_t tfw_alias_tmpl_claims(uint8_t *out, uint16_t cap, uint16_t *len,
                                   const struct tfw_alias_parts *p)
{
    tfw_writer_t w;
    tfw_status_t st;

    /* The set is under 256 bytes (TFW_ALIAS_CLAIMS_LEN), so the 8-bit writer
     * holds it; a larger room is clamped, not wrapped. */
    tfw_writer_init(&w, out, (uint8_t)(cap > 0xFFu ? 0xFFu : cap));
    st = tfw_uccs_encode_v2(&w, p->nonce, TFW_ALIAS_NONCE_LEN, p->ueid,
                            p->fw_hash, dsd);
    *len = tfw_writer_len(&w);
    return st;
}
