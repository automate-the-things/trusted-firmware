/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Version 1 of the alias certificate's claims set: the template every attesting
 * image signs today, with the claims set of src/caps/uccs.c as its tail.
 *
 * The bytes and the tables are alias.c's, moved here unchanged behind
 * alias_tmpl.h; the pinned vectors in test/unit/test_alias.c, test_csr.c and
 * test_uccs.c are what hold them still. Why a template at all, and what each
 * hole is, is in alias.c's header comment.
 */

#include <stddef.h>
#include "alias.h"
#include "alias_tmpl.h"
#include "attest.h"
#include "tmpl.h"
#include "uccs.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"

/* Offsets of the two holes inside the prefix, and the widths that bound them.
 * They are literals checked by the vectors, not computed from the template --
 * a computed offset agrees with a broken template as readily as with a right
 * one. */
#define TBS_OFF_SERIAL 11u
#define TBS_OFF_SPKI  139u

/*
 * The TBSCertificate prefix: everything up to and including the OCTET STRING
 * header that the claims set fills.
 *
 * Read it against RFC 5280 section 4.1. The lengths are baked in, so a change
 * to any constant below -- a longer common name, a different validity -- moves
 * three or four of them at once, and the vectors are what catch a move that was
 * not carried all the way through.
 */
const uint8_t tfw_alias_tmpl_prefix[TFW_ALIAS_TBS_PREFIX_LEN] TFW_PROGMEM = {
    /* TBSCertificate SEQUENCE, 0x019B = 411 bytes of content */
    0x30, 0x82, 0x01, 0x9B,
    /* version [0] EXPLICIT INTEGER 2 -- v3, which extensions require */
    0xA0, 0x03, 0x02, 0x01, 0x02,
    /* serialNumber INTEGER, 8 bytes. THE HOLE: see SERIAL_LEN for why the
     * leading byte is forced into 0x40..0x7F. */
    0x02, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* signature AlgorithmIdentifier: ecdsa-with-SHA256, 1.2.840.10045.4.3.2.
     * No parameters, per RFC 5758 section 3.2. */
    0x30, 0x0A, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02,
    /* issuer RDNSequence: CN=tfw DeviceID. A product constant: the DeviceID
     * certificate is issued off-device at provisioning, so the device knows its
     * issuer's name and not its key. */
    0x30, 0x17, 0x31, 0x15, 0x30, 0x13, 0x06, 0x03, 0x55, 0x04, 0x03, 0x13,
    0x0C, 0x74, 0x66, 0x77, 0x20, 0x44, 0x65, 0x76, 0x69, 0x63, 0x65, 0x49,
    0x44,
    /* validity: notBefore 20200101000000Z as UTCTime, notAfter
     * 99991231235959Z as GeneralizedTime. RFC 5280 section 4.1.2.5 gives that
     * value for "no well-defined expiration", and section 4.1.2.5.1 is why the
     * two use different types: through 2049 UTCTime, from 2050 GeneralizedTime.
     * NO PART IN THIS FAMILY HAS A CLOCK, so these dates carry no information
     * and must not be read as any. Freshness is the nonce, always. */
    0x30, 0x20, 0x17, 0x0D, 0x32, 0x30, 0x30, 0x31, 0x30, 0x31, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x30, 0x5A, 0x18, 0x0F, 0x39, 0x39, 0x39, 0x39, 0x31,
    0x32, 0x33, 0x31, 0x32, 0x33, 0x35, 0x39, 0x35, 0x39, 0x5A,
    /* subject RDNSequence: CN=tfw Alias. The per-device identity is the ueid
     * claim, not a name -- a name assembled from a DeviceID would have to be
     * hex-formatted on the device for no verifier's benefit. */
    0x30, 0x14, 0x31, 0x12, 0x30, 0x10, 0x06, 0x03, 0x55, 0x04, 0x03, 0x13,
    0x09, 0x74, 0x66, 0x77, 0x20, 0x41, 0x6C, 0x69, 0x61, 0x73,
    /* subjectPublicKeyInfo: id-ecPublicKey with prime256v1, then a BIT STRING
     * of 0 unused bits holding 0x04 and the uncompressed point. THE HOLE. */
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02,
    0x01, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03,
    0x42, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* extensions [3] EXPLICIT SEQUENCE OF Extension, holding exactly two.
     *
     * The first is the TCG DICE Attestation Architecture r23 section 6.1.1
     * DiceTcbInfo, non-critical, carrying flags and vendorInfo:
     *   06 06 67 81 05 05 04 01   tcg-dice-TcbInfo, 2.23.133.5.4.1
     *   04 14                     extnValue OCTET STRING, wrapping
     *   30 12                       DiceTcbInfo ::= SEQUENCE {
     *   87 01 00                      flags [7] IMPLICIT OperationalFlags,
     *   88 0D ...                     vendorInfo [8] IMPLICIT OCTET STRING }
     * flags is a BIT STRING with no bit set: this template is the element
     * root's, which does not set notSecure (bit 1). A software root sets it --
     * 87 02 06 40 -- and SOFT_PREFIX below carries that, the software root
     * type and the six lengths they lengthen; the auto provider without an
     * element mints one.
     *
     * vendorInfo names the root type. Its content is exactly the bytes
     * go-xkms v0.65.0-alpha's RootTypeVendorInfo returns
     * (pkg/attestation/dice/roottype.go), the DER of an OID:
     *   hardware  06 0B 2B 06 01 04 01 81 E5 41 65 18 01   1.3.6.1.4.1.29377.101.24.1
     *   software  06 0B 2B 06 01 04 01 81 E5 41 65 18 02   1.3.6.1.4.1.29377.101.24.2
     * Every tier but the soft root -- an element, a TPM -- is a hardware root.
     *
     * The second is the evidence:
     *   06 06 67 81 05 05 04 06   tcg-dice-UCCS-evidence, 2.23.133.5.4.6
     *   01 01 FF                  critical
     *   04 81 9D ...              extnValue OCTET STRING, wrapping
     *   30 81 9A                    UccsEvidence ::= SEQUENCE {
     *   04 81 97                      uccs OCTET STRING }  -- THE HOLE
     *
     * CRITICAL on purpose. This is not a general-purpose identity certificate
     * and must not be mistaken for one: a relying party that cannot read the
     * evidence has no business accepting the key it certifies, and a
     * non-critical extension is one a parser may silently drop. */
    0xA3, 0x81, 0xD1, 0x30, 0x81, 0xCE,
    0x30, 0x1E, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x14,
    0x30, 0x12, 0x87, 0x01, 0x00,
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x01,
    0x30, 0x81, 0xAB, 0x06, 0x06, 0x67,
    0x81, 0x05, 0x05, 0x04, 0x06, 0x01, 0x01, 0xFF, 0x04, 0x81, 0x9D, 0x30,
    0x81, 0x9A, 0x04, 0x81, 0x97
};

#define TBS_PREFIX_LEN ((uint16_t)sizeof tfw_alias_tmpl_prefix)
#define TBS_LEN        TFW_ALIAS_TBS_LEN

/* The claims set is the tail of the TBS, not a patch into it. If that ever
 * stopped being true the template would need room for it and alias.c would
 * need a third hole, so it is asserted rather than remembered. */
_Static_assert(TBS_PREFIX_LEN == 264u, "the TBS template prefix changed size");
_Static_assert(TBS_LEN == 415u, "the TBSCertificate changed size");
_Static_assert(TFW_ALIAS_CLAIMS_LEN == TFW_UCCS_LEN,
               "version 1's claims set is uccs.c's");
_Static_assert(TFW_ALIAS_CLAIMS_OFF_UEID == TFW_UCCS_OFF_UEID
                   && TFW_ALIAS_CLAIMS_UEID_LEN == TFW_UCCS_UEID_LEN,
               "the CSR reads version 1's UEID where uccs.c does not put it");
/* The extensions field's constant part: the [3] wrapper, the SEQUENCE OF, the
 * whole DiceTcbInfo Extension, then the evidence Extension, its OID, the
 * critical flag and the three nested length headers down to the claims set. */
#define TBS_EXT_HEADER_LEN 61u
_Static_assert(TBS_OFF_SPKI + TFW_ALIAS_POINT_LEN
                   == TBS_PREFIX_LEN - TBS_EXT_HEADER_LEN,
               "the public key hole no longer ends where the extensions begin");
/* The spans the possession CSR reads out of this template. Each ends exactly
 * where it must: the key header at the key, the Extension at the claims set. */
_Static_assert(TFW_ALIAS_TBS_OFF_SPKI_HDR + TFW_ALIAS_TBS_SPKI_HDR_LEN
                   == TBS_OFF_SPKI,
               "the SubjectPublicKeyInfo header no longer ends at the point");
_Static_assert(TFW_ALIAS_TBS_OFF_UCCS_EXT + TFW_ALIAS_TBS_UCCS_EXT_LEN
                   == TBS_PREFIX_LEN,
               "the evidence Extension no longer ends at the claims set");

/*
 * The serial number, from the nonce.
 *
 * A CA that reissues one serial with different contents has broken the one
 * thing a serial is for, so this varies per challenge. The leading byte is read
 * TFW_TMPL_POS, which clears its high bit and sets its 0x40 bit and so puts it
 * in 0x40..0x7F: DER INTEGERs are signed and minimally encoded, so a leading
 * byte of 0x00 would need stripping and one at or above 0x80 would need a zero
 * prepended. Either would make the serial's width depend on the nonce, and a
 * template cannot have a field that changes length.
 */
#define SERIAL_LEN 8u

/* The signature AlgorithmIdentifier inside the TBS, which RFC 5280 section
 * 4.1.1.2 requires Certificate.signatureAlgorithm to repeat. It is read twice
 * from the one copy, so the two cannot differ. */
#define TBS_OFF_SIG_ALG TFW_ALIAS_TBS_OFF_SIG_ALG
#define SIG_ALG_LEN     TFW_ALIAS_SIG_ALG_LEN
_Static_assert(TBS_OFF_SERIAL + SERIAL_LEN == TBS_OFF_SIG_ALG,
               "the AlgorithmIdentifier no longer follows the serial");

#define S_TBS(k)  ((uint8_t)((k) | TFW_ALIAS_SRC_TBS))

/*
 * The certificate's template: the TBS, then the signatureAlgorithm that follows
 * it. All but the last step are the TBSCertificate -- the bytes the DeviceID
 * key signs -- and the last is read only by the windowing pass.
 */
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
 * A software root's certificate: the soft prefix, read as the own source,
 * beside the TBS prefix.
 *
 * TCG DICE Attestation Architecture r23 has a software root set notSecure, bit
 * 1 of OperationalFlags, and as a DER named-bit BIT STRING that is 87 02 06 40:
 * one byte more than the element's 87 01 00. Its vendorInfo names the software
 * root type, the same length as the element's hardware one. So the
 * DiceTcbInfo, its OCTET STRING, its Extension, the SEQUENCE OF, [3] and the
 * TBS each grow by one, and the certificate with them. Those are the only
 * bytes that differ: the TBS header first, then the extensions down to the end
 * of the DiceTcbInfo Extension. Everything else is the TBS prefix's, so the two
 * cannot drift apart.
 */
const uint8_t tfw_alias_tmpl_soft_prefix[TFW_ALIAS_SOFT_PREFIX_LEN] TFW_PROGMEM = {
    0x30, 0x82, 0x01, 0x9C,
    0xA3, 0x81, 0xD2, 0x30, 0x81, 0xCF,
    0x30, 0x1F, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x15,
    0x30, 0x13, 0x87, 0x02, 0x06, 0x40,
    /* vendorInfo: RootTypeVendorInfo's software OID, 1.3.6.1.4.1.29377.101.24.2 */
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x02
};

#define SOFT_TBS_HDR_LEN 4u   /* 30 82 hi lo */
#define SOFT_TCB_EXT_LEN 39u  /* [3], SEQUENCE OF, the DiceTcbInfo Extension */
#define SOFT_TBS_LEN     TFW_ALIAS_SOFT_TBS_LEN
_Static_assert(sizeof tfw_alias_tmpl_soft_prefix
                   == SOFT_TBS_HDR_LEN + SOFT_TCB_EXT_LEN,
               "the software root's template changed size");
_Static_assert(SOFT_TBS_LEN == 416u, "the software root's TBS changed size");
/* The element's counterpart of SOFT_TCB_EXT_LEN is the 38 bytes between the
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

/* Version 1 binds nothing beyond the parts. */
tfw_status_t tfw_alias_tmpl_take(void)
{
    return TFW_OK;
}

/* The measurement only: version 1 binds no layers, so it keeps none. */
void tfw_alias_tmpl_measure(uint8_t out[32])
{
    tfw_attest_measurement(out);
}

void tfw_alias_tmpl_layers(struct tfw_alias_parts *p)
{
    p->layer_fw  = NULL;
    p->layer_app = NULL;
    p->layer_s   = NULL;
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
    st = tfw_uccs_encode(&w, p->nonce, TFW_ALIAS_NONCE_LEN, p->ueid,
                         p->fw_hash);
    *len = tfw_writer_len(&w);
    return st;
}
