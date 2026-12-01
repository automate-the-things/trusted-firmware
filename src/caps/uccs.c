/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The Unprotected CWT Claims Set that travels in tcg-dice-UCCS-evidence.
 *
 * WHY THE NONCE LIVES HERE AND NOT IN DiceTcbInfo.vendorInfo. TCG DICE
 * Attestation Architecture r23 section 6.1.4 defines this extension for exactly
 * this: a CWT claims set carried in a certificate, unsigned on its own because
 * "the certificate signature authenticates, and integrity protects UCCS
 * contents". vendorInfo is an OCTET STRING whose meaning is the vendor's, so a
 * nonce placed there is a private convention every verifier has to be told
 * about. A nonce placed here is a registered EAT claim in a registered
 * extension, and a verifier that has never heard of this product can still read
 * it.
 *
 * THIS IS NOT A CBOR LIBRARY AND MUST NOT BECOME ONE. The plan rejected CBOR on
 * the wire because a general encoder does not fit; that judgement has not
 * changed. What is here is four emit routines over one head-encoding primitive,
 * which is all a claims set of fixed shape needs. Everything it emits is either
 * a constant from flash or one of three fixed-width values.
 *
 * THE CLAIM KEYS, and where each was verified:
 *
 *   nonce         10   RFC 9711 (EAT) section 10.2, "Claim Key: 10", value
 *                      bstr 8..64. Ours is 32: the enrolment profile carries
 *                      SHA-256 of an ACME key authorization, because the raw
 *                      "<token>.<RFC 7638 thumbprint>" is 87 bytes and does not
 *                      fit the claim at all. The HOST hashes it; the device
 *                      receives 32 bytes and places them verbatim.
 *   ueid         256   RFC 9711 section 10.2, "CWT Claim Key: 256", value
 *                      bstr 7..33. Section 4.2.1.1 requires a leading TYPE
 *                      BYTE; 0x01 (RAND) is the type for a stored random
 *                      identifier of at least 128 bits, which is what a
 *                      16-byte DeviceID is.
 *   measurements 273   RFC 9711 section 10.2, value an array of
 *                      [content-type, content]. Section 4.2.16 requires an
 *                      EVIDENCE CoSWID when the CoSWID format is used, and
 *                      names the format by CoAP Content-Format id -- 258,
 *                      application/swid+cbor, registered by RFC 9393 section
 *                      6.4.
 *
 * EAT has NO scalar "firmware hash" claim. Carrying the measurement therefore
 * costs a CoSWID, and the alternative -- a private claim key -- would be the
 * same private convention this extension was chosen to avoid. The CoSWID here
 * is the smallest RFC 9393 permits: the four mandatory fields plus one file
 * entry holding one hash-entry. hash-alg-id 1 is sha-256 in the IANA Named
 * Information Hash Algorithm registry, which RFC 9393 section 2.9.1 points at.
 *
 * CORE-DETERMINISTIC CBOR, RFC 8949 section 4.2.1, and it is a requirement
 * rather than tidiness. DICE r23 section 6.1.4 makes the issuer responsible for
 * the extension's contribution to the CDI, so one claims set must have exactly
 * one encoding -- otherwise the verifier re-encodes what it parsed, gets
 * different bytes, and the contribution no longer means what the spec says.
 * Three rules produce it and all three are structural here: definite lengths
 * only (head() has no indefinite form), the smallest head that fits the
 * argument (head() picks it), and map keys in ascending order (written that way
 * throughout, including inside the CoSWID).
 */

#include <string.h>
#include "uccs.h"
#include "tfw/crypto.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"

/* CBOR major types, RFC 8949 section 3.1. */
#define MT_UINT  0u
#define MT_BSTR  2u
#define MT_TSTR  3u
#define MT_ARRAY 4u
#define MT_MAP   5u

/* CWT claim keys. */
#define CLAIM_NONCE        10u
#define CLAIM_UEID        256u
#define CLAIM_MEASUREMENTS 273u

/* RFC 9711 section 4.2.1.1: a stored random identifier of at least 128 bits. */
#define UEID_TYPE_RAND 0x01u

/* CoAP Content-Format for application/swid+cbor, RFC 9393 section 6.4. */
#define CF_SWID_CBOR 258u

/* CoSWID map keys, RFC 9393 section 2.3 and the index table in its appendix. */
#define CO_TAG_ID       0u
#define CO_SOFTWARE_NAME 1u
#define CO_ENTITY        2u
#define CO_EVIDENCE      3u
#define CO_HASH          7u
#define CO_TAG_VERSION  12u
#define CO_FILE         17u
#define CO_FS_NAME      24u
#define CO_ENTITY_NAME  31u
#define CO_ROLE         33u
#define ROLE_TAG_CREATOR 1u

/* IANA Named Information Hash Algorithm registry: 1 is sha-256. */
#define NI_SHA256 1u

/* Everything outside the CoSWID: the three map keys, the nonce and ueid byte
 * strings and the measurements wrapper. Stated as an equation so a change to
 * either constant that does not hold it is a compile error rather than a
 * claims set whose inner length field disagrees with its contents. */
#define UCCS_ENVELOPE_LEN 67u
_Static_assert(TFW_UCCS_LEN == UCCS_ENVELOPE_LEN + TFW_UCCS_COSWID_LEN,
               "the claims set length and its CoSWID length disagree");

/* The UEID's place, from what precedes it: the map head, the nonce key, the
 * nonce's two-byte head and the nonce, the three-byte ueid key, and the ueid's
 * own one-byte head. */
_Static_assert(TFW_UCCS_UEID_LEN == TFW_ATTEST_ID_LEN + 1u,
               "the UEID is no longer the type byte and the DeviceID");
_Static_assert(TFW_UCCS_OFF_UEID == 1u + 1u + 2u + TFW_ALIAS_NONCE_LEN + 3u + 1u,
               "the UEID is no longer where the possession CSR reads it");

/*
 * Product constants. They identify the SOFTWARE, not the device -- the device
 * is the ueid claim -- so they are the same in every image of a given firmware
 * and contribute to the CDI by being part of what is measured.
 *
 * TAG_ID is uuid5(NAMESPACE_URL,
 * "https://github.com/jeremyhahn/trusted-firmware/coswid/firmware") =
 * bcc71007-1a66-53c1-967e-f0d3d5ede421, computed once and frozen. It is
 * written out rather than derived because a tag id that a device computes is
 * a tag id that changes when the derivation changes.
 */
static const uint8_t TAG_ID[16] TFW_PROGMEM = {
    0xBC, 0xC7, 0x10, 0x07, 0x1A, 0x66, 0x53, 0xC1,
    0x96, 0x7E, 0xF0, 0xD3, 0xD5, 0xED, 0xE4, 0x21
};
static const uint8_t SW_NAME[3]  TFW_PROGMEM = { 't', 'f', 'w' };
static const uint8_t ENT_NAME[3] TFW_PROGMEM = { 't', 'f', 'w' };
static const uint8_t FS_NAME[3]  TFW_PROGMEM = { 'a', 'p', 'p' };

/*
 * One head, four shapes.
 *
 * CBOR heads are BIG-endian, which is why this shifts rather than calling
 * tfw_write_u16 -- that one is little-endian because the wire is, and using it
 * here would produce a claims set no decoder accepts.
 *
 * Only the three shortest argument forms exist. Nothing in this claims set is
 * longer than 65535, and an encoder that could emit a form it never emits is
 * flash spent on a branch no test can reach.
 */
static void head(tfw_writer_t *w, uint8_t major, uint16_t arg)
{
    uint8_t mt = (uint8_t)(major << 5);

    if (arg < 24u) {
        tfw_write_u8(w, (uint8_t)(mt | (uint8_t)arg));
    } else if (arg < 256u) {
        tfw_write_u8(w, (uint8_t)(mt | 24u));
        tfw_write_u8(w, (uint8_t)arg);
    } else {
        tfw_write_u8(w, (uint8_t)(mt | 25u));
        tfw_write_u8(w, (uint8_t)(arg >> 8));
        tfw_write_u8(w, (uint8_t)arg);
    }
}

/* A byte or text string whose content is in flash. One routine for both,
 * because the only difference between them is the major type. */
static void str_pgm(tfw_writer_t *w, uint8_t major, const uint8_t *p, uint8_t n)
{
    uint8_t i;

    head(w, major, n);
    for (i = 0u; i < n; i++) {
        tfw_write_u8(w, tfw_pgm_u8(&p[i]));
    }
}

static void bstr(tfw_writer_t *w, const uint8_t *p, uint8_t n)
{
    head(w, MT_BSTR, n);
    tfw_write_blob(w, p, n);
}

/*
 * The evidence CoSWID: the smallest tag RFC 9393 permits that carries a
 * measurement.
 *
 * tag-id, software-name, entity and tag-version are mandatory and say nothing
 * interesting; they are here because a tag without them is not a CoSWID. The
 * payload is the one file entry, and label 3 (evidence) rather than 6 (payload)
 * because RFC 9711 section 4.2.16 requires evidence: a payload tag would claim
 * this is what was INSTALLED, where what we can honestly say is what was
 * MEASURED.
 */
static void coswid(tfw_writer_t *w, const uint8_t *fw_hash)
{
    head(w, MT_MAP, 5u);

    head(w, MT_UINT, CO_TAG_ID);
    str_pgm(w, MT_BSTR, TAG_ID, (uint8_t)sizeof TAG_ID);

    head(w, MT_UINT, CO_SOFTWARE_NAME);
    str_pgm(w, MT_TSTR, SW_NAME, (uint8_t)sizeof SW_NAME);

    head(w, MT_UINT, CO_ENTITY);
    head(w, MT_MAP, 2u);
    head(w, MT_UINT, CO_ENTITY_NAME);
    str_pgm(w, MT_TSTR, ENT_NAME, (uint8_t)sizeof ENT_NAME);
    head(w, MT_UINT, CO_ROLE);
    head(w, MT_UINT, ROLE_TAG_CREATOR);

    head(w, MT_UINT, CO_EVIDENCE);
    head(w, MT_MAP, 1u);
    head(w, MT_UINT, CO_FILE);
    head(w, MT_MAP, 2u);
    head(w, MT_UINT, CO_HASH);
    head(w, MT_ARRAY, 2u);          /* hash-entry = [hash-alg-id, hash-value] */
    head(w, MT_UINT, NI_SHA256);
    bstr(w, fw_hash, TFW_SHA256_LEN);
    head(w, MT_UINT, CO_FS_NAME);
    str_pgm(w, MT_TSTR, FS_NAME, (uint8_t)sizeof FS_NAME);

    head(w, MT_UINT, CO_TAG_VERSION);
    head(w, MT_UINT, 0u);
}

/* The nonce and ueid claims, the first two of either version's map. */
static void emit_nonce_ueid(tfw_writer_t *w, const uint8_t *nonce, const uint8_t *ueid)
{
    head(w, MT_UINT, CLAIM_NONCE);
    bstr(w, nonce, TFW_ALIAS_NONCE_LEN);

    /* The type byte is part of the UEID, not a wrapper around it: RFC 9711
     * gives it as the first byte of the value, which is why this emits a
     * 17-byte string and not a 16-byte one inside something. */
    head(w, MT_UINT, CLAIM_UEID);
    head(w, MT_BSTR, TFW_UCCS_UEID_LEN);
    tfw_write_u8(w, UEID_TYPE_RAND);
    tfw_write_blob(w, ueid, TFW_ATTEST_ID_LEN);
}

/* The measurements claim, the last of either version's map (273 sorts after
 * every other key either version carries). */
static void emit_measurements(tfw_writer_t *w, const uint8_t *fw_hash)
{
    head(w, MT_UINT, CLAIM_MEASUREMENTS);
    head(w, MT_ARRAY, 1u);          /* measurements-type = [+ format] */
    head(w, MT_ARRAY, 2u);          /* [content-type, content] */
    head(w, MT_UINT, CF_SWID_CBOR);
    head(w, MT_BSTR, TFW_UCCS_COSWID_LEN);
    coswid(w, fw_hash);
}

tfw_status_t tfw_uccs_encode(tfw_writer_t *w,
                           const uint8_t *nonce, uint8_t nonce_len,
                           const uint8_t *ueid,
                           const uint8_t *fw_hash)
{
    /* The width is the contract, so it is checked rather than trusted. A short
     * nonce padded to length would be a claims set that says the verifier
     * challenged with bytes it never sent. */
    if (nonce_len != TFW_ALIAS_NONCE_LEN) {
        return TFW_ERR_RANGE;
    }

    head(w, MT_MAP, 3u);
    emit_nonce_ueid(w, nonce, ueid);
    emit_measurements(w, fw_hash);

    /* Asked once, at the end. The writer refuses an overflowing write outright
     * rather than truncating it, so what is in the buffer is either all of the
     * claims set or not a claims set at all. */
    if (!tfw_writer_ok(w)) {
        return TFW_ERR_TOO_LONG;
    }
    return TFW_OK;
}

#if defined(TFW_FEATURE_HSM) && TFW_FEATURE_HSM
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
_Static_assert(V2_HEAD_LEN == TFW_UCCS_OFF_UEID + TFW_UCCS_UEID_LEN,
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

    head(w, MT_MAP, 5u);
    emit_nonce_ueid(w, nonce, ueid);

    head(w, MT_UINT, CLAIM_EAT_PROFILE);
    head(w, MT_TSTR, PROFILE_URI_LEN);
    for (i = 0u; i < (uint8_t)sizeof PROFILE_PREFIX; i++) {
        tfw_write_u8(w, tfw_pgm_u8(&PROFILE_PREFIX[i]));
    }
    tfw_write_u8(w, (uint8_t)('0' + TFW_UCCS_VERSION));

    head(w, MT_UINT, CLAIM_SUBMODS);

    /* submods = { "a6": Detached-Submodule-Digest }. dsd is copied as handed
     * over: the caller takes it fresh per ATTEST_CERT (owner, item 388 c). */
    head(w, MT_MAP, 1u);
    str_pgm(w, MT_TSTR, SUBMOD_A6, (uint8_t)sizeof SUBMOD_A6);
    tfw_write_blob(w, dsd, TFW_HSM_DSD_LEN);

    emit_measurements(w, fw_hash);

    if (!tfw_writer_ok(w)) {
        return TFW_ERR_TOO_LONG;
    }
    return TFW_OK;
}
#endif /* TFW_FEATURE_HSM */
