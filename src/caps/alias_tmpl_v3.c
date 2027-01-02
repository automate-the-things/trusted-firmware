/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Version 3 of the alias certificate's claims set (#1555): the layout of the
 * claims-layout ADR (docs/manifest-device-layers/adr-claims-layout.md),
 * encoded by src/caps/uccs_v3.c -- oemid (PEN 29377), hwmodel,
 * and measurements (273) with one evidence file per layer.
 *
 * One file for every layer set. The makefile names the set's numbers in
 * TFW_ALIAS_TMPL_HEADER: alias_tmpl_v3.h for "fw" alone, alias_tmpl_v3_app.h
 * for "fw" and "app", and alias_tmpl_v3_hsm.h and alias_tmpl_v3_app_hsm.h for
 * the same two in an image that keeps the security-event record, and
 * alias_tmpl_v3_s.h for "fw" and "s", the certificate the DICE partition mints
 * under TF-M. Every length below is computed from the set's claims
 * length, and each head around the claims set takes the form its length
 * decides -- 81 under 256 bytes, 82 from 256 -- which the build writes as
 * TFW_ALIAS_V3_F_* (alias_tmpl_v3_der.h) and the asserts below hold to the
 * lengths. Everything before the extensions is
 * version 1's byte for byte but for the TBS length; why a template at all,
 * and what each hole is, is in alias.c's header comment and alias_tmpl_v1.c.
 * The pinned vectors in test/unit/test_csr_v3.c hold the bytes still.
 */

#include <stddef.h>
#include <string.h>
#include "alias.h"
#include "alias_tmpl.h"
#include "attest.h"
#include "../core/app_runner.h"
#include "tmpl.h"
#include "uccs_v3.h"
/* The tag-id and the version's bytes: this object alone includes it, so a new
 * tag-id recompiles nothing else (alias_tmpl_v3.h). */
#include "alias_v3_id.h"
#include "../core/hsm_digest.h"
#include "../core/writer16.h"
#include "../crypto/sha256.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"

/* Offsets of the two holes inside the prefix: version 1's. */
#define TBS_OFF_SERIAL 11u
#define TBS_OFF_SPKI  139u

#define HI(n) ((uint8_t)((n) >> 8))
#define LO(n) ((uint8_t)((n) & 0xFFu))

#define F_CLAIMS   TFW_ALIAS_V3_F_CLAIMS
#define F_UCCS     TFW_ALIAS_V3_F_UCCS
#define F_EVID_OCT TFW_ALIAS_V3_F_EVID_OCT
#define F_EVID_EXT TFW_ALIAS_V3_F_EVID_EXT
#define F_EXTS_SEQ TFW_ALIAS_V3_F_EXTS_SEQ
#define F_EXTS_TAG TFW_ALIAS_V3_F_EXTS_TAG
#define HEAD(f, tag, n) TFW_ALIAS_V3_DER_HEAD(f, tag, n)
#define HLEN(f)         TFW_ALIAS_V3_HEAD_LEN(f)

/* Each length from what it encloses: the claims set, UccsEvidence,
 * extnValue, the evidence Extension, the SEQUENCE OF, [3], the TBS. */
#define UCCS_OCT_LEN  (HLEN(F_CLAIMS) + TFW_ALIAS_CLAIMS_LEN)
#define EVID_OCT_LEN  (HLEN(F_UCCS) + UCCS_OCT_LEN)
#define EVID_EXT_LEN  (8u + 3u + HLEN(F_EVID_OCT) + EVID_OCT_LEN)
#define EXTS_SEQ_LEN  (32u + HLEN(F_EVID_EXT) + EVID_EXT_LEN)
#define EXTS_TAG_LEN  (HLEN(F_EXTS_SEQ) + EXTS_SEQ_LEN)
#define TBS_LEN       TFW_ALIAS_TBS_LEN
#define TBS_BODY_LEN  (TBS_LEN - 4u)

/*
 * The TBSCertificate prefix, read against RFC 5280 section 4.1. The evidence
 * Extension's four heads and the claims set's, in the 81 form with a short
 * version under the two layer sets without the record (each takes 82 n n where
 * its length passes 255):
 *   30 81 nn                  Extension
 *   06 06 67 81 05 05 04 06   tcg-dice-UCCS-evidence, 2.23.133.5.4.6
 *   01 01 FF                  critical
 *   04 81 nn                  extnValue OCTET STRING, wrapping
 *   30 81 nn                    UccsEvidence ::= SEQUENCE {
 *   04 81 nn                      uccs OCTET STRING }  -- THE HOLE
 */
const uint8_t tfw_alias_tmpl_prefix[] TFW_PROGMEM = {
    /* TBSCertificate SEQUENCE */
    0x30, 0x82, HI(TBS_BODY_LEN), LO(TBS_BODY_LEN),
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
    /* validity: 20200101000000Z to 99991231235959Z */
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
    /* extensions [3] EXPLICIT; SEQUENCE OF Extension */
    HEAD(F_EXTS_TAG, 0xA3, EXTS_TAG_LEN),
    HEAD(F_EXTS_SEQ, 0x30, EXTS_SEQ_LEN),
    /* DiceTcbInfo, non-critical, flags and vendorInfo: the element root's,
     * version 1's (hardware root type, 1.3.6.1.4.1.29377.101.24.1). */
    0x30, 0x1E, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x14,
    0x30, 0x12, 0x87, 0x01, 0x00,
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x01,
    /* the evidence Extension, CRITICAL, down to the claims set */
    HEAD(F_EVID_EXT, 0x30, EVID_EXT_LEN),
    0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x06, 0x01, 0x01, 0xFF,
    HEAD(F_EVID_OCT, 0x04, EVID_OCT_LEN),
    HEAD(F_UCCS, 0x30, UCCS_OCT_LEN),
    HEAD(F_CLAIMS, 0x04, TFW_ALIAS_CLAIMS_LEN)
};

#define TBS_PREFIX_LEN ((uint16_t)sizeof tfw_alias_tmpl_prefix)

/* Each head in the minimal form for its length (DER, X.690 10.1): 81 from
 * 128 to 255, 82 from 256; the software root's extensions [3] and SEQUENCE
 * OF, one byte longer, in the same form as the element's, since one form
 * serves both. The TBS in the 82. */
#define FORM_FITS(f, n) ((f) == 1 ? ((n) >= 0x80u && (n) <= 0xFFu) \
                                  : ((f) == 2 && (n) > 0xFFu && (n) <= 0xFFFFu))
/* The claims set's own head, and the two steps that copy it with 8-bit
 * counts (alias_tmpl_v3_der.h) cover it. */
_Static_assert(FORM_FITS(F_CLAIMS, TFW_ALIAS_CLAIMS_LEN),
               "the claims set's head is not its length's form");
_Static_assert(TFW_ALIAS_CLAIMS_LEN <= 2u * 0xFFu,
               "the claims set passes what two template steps copy");
_Static_assert(FORM_FITS(F_UCCS, UCCS_OCT_LEN),
               "UccsEvidence's head is not its length's form");
_Static_assert(FORM_FITS(F_EVID_OCT, EVID_OCT_LEN),
               "extnValue's head is not its length's form");
_Static_assert(FORM_FITS(F_EVID_EXT, EVID_EXT_LEN),
               "the evidence Extension's head is not its length's form");
_Static_assert(FORM_FITS(F_EXTS_SEQ, EXTS_SEQ_LEN) && FORM_FITS(F_EXTS_SEQ, EXTS_SEQ_LEN + 1u),
               "the SEQUENCE OF Extension's head is not its length's form");
_Static_assert(FORM_FITS(F_EXTS_TAG, EXTS_TAG_LEN) && FORM_FITS(F_EXTS_TAG, EXTS_TAG_LEN + 1u),
               "the extensions [3] head is not its length's form");
_Static_assert(TBS_BODY_LEN > 0xFFu && TBS_BODY_LEN + 1u <= 0xFFFFu,
               "the TBSCertificate left the 82 form");
_Static_assert(TFW_ALIAS_CLAIMS_LEN
                   == (TFW_ALIAS_V3_LAYER_S
                           ? TFW_UCCS_V3_S_LEN(TFW_ALIAS_V3_LAYER_APP, TFW_ALIAS_V3_HSM,
                                               TFW_ALIAS_V3_SW_VERSION_LEN)
                           : TFW_UCCS_V3_LEN(TFW_ALIAS_V3_LAYER_APP, TFW_ALIAS_V3_HSM,
                                             TFW_ALIAS_V3_SW_VERSION_LEN)),
               "the header's claims length is not its layer set's");
_Static_assert(TFW_ALIAS_V3_SW_VERSION_LEN >= 1u && TFW_ALIAS_V3_SW_VERSION_LEN <= 255u,
               "the software version is 1 to 255 bytes");
_Static_assert(TFW_ALIAS_CLAIMS_OFF_UEID == TFW_UCCS_V3_OFF_UEID
                   && TFW_ALIAS_CLAIMS_UEID_LEN == 17u,
               "the CSR reads version 3's UEID where uccs_v3.c does not put it");
_Static_assert(TFW_ALIAS_HWMODEL_LEN == TFW_UCCS_V3_HWMODEL_LEN,
               "alias.c's hwmodel is not the claims set's width");
/* hwmodel's board number is the board profile's TFW_HWMODEL_BOARD, the go-xkms
 * EAT profile's (section 3). A board without one never sends the reserved 0. */
_Static_assert(TFW_HWMODEL_BOARD >= 1u && TFW_HWMODEL_BOARD <= 0xFFFFu,
               "this board has no TFW_HWMODEL_BOARD: a version 3 image needs its go-xkms board number");
/* Declared []: a short initializer would otherwise be zero-filled to the
 * header's length and pass every size check. */
_Static_assert(sizeof tfw_alias_tmpl_prefix == TFW_ALIAS_TBS_PREFIX_LEN,
               "the TBS prefix initializer is not TFW_ALIAS_TBS_PREFIX_LEN bytes");

/* The extensions field's constant part: [3], the SEQUENCE OF, the DiceTcbInfo
 * Extension, then the evidence Extension down to the claims set. */
#define TBS_EXT_HEADER_LEN (TFW_ALIAS_V3_EXTS_HEADS_LEN + 32u + TFW_ALIAS_TBS_UCCS_EXT_LEN)
_Static_assert(TBS_OFF_SPKI + TFW_ALIAS_POINT_LEN
                   == TBS_PREFIX_LEN - TBS_EXT_HEADER_LEN,
               "the public key hole no longer ends where the extensions begin");
_Static_assert(TFW_ALIAS_TBS_OFF_SPKI_HDR + TFW_ALIAS_TBS_SPKI_HDR_LEN
                   == TBS_OFF_SPKI,
               "the SubjectPublicKeyInfo header no longer ends at the point");
_Static_assert(TFW_ALIAS_TBS_OFF_UCCS_EXT + TFW_ALIAS_TBS_UCCS_EXT_LEN
                   == TBS_PREFIX_LEN,
               "the evidence Extension no longer ends at the claims set");
_Static_assert(TFW_ALIAS_TBS_UCCS_EXT_LEN
                   == HLEN(F_EVID_EXT) + 8u + 3u + HLEN(F_EVID_OCT) + HLEN(F_UCCS) + HLEN(F_CLAIMS),
               "the evidence Extension's header is not its heads, OID and flag");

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
    TFW_ALIAS_CLAIMS_STEPS,
    /* Certificate.signatureAlgorithm */
    { S_TBS(TFW_TMPL_PGM), TBS_OFF_SIG_ALG, SIG_ALG_LEN }
};

_Static_assert(sizeof tfw_alias_tmpl_steps / sizeof tfw_alias_tmpl_steps[0]
                   == TFW_ALIAS_CERT_STEPS,
               "the certificate's step count changed");

/*
 * A software root's certificate: notSecure set (87 02 06 40), one byte more
 * than the element's, so the DiceTcbInfo, its OCTET STRING, its Extension, the
 * SEQUENCE OF, [3] and the TBS each grow by one. Its vendorInfo is the
 * software root type. These are the only bytes that differ from the prefix.
 */
#define SOFT_BODY_LEN (TBS_BODY_LEN + 1u)
const uint8_t tfw_alias_tmpl_soft_prefix[] TFW_PROGMEM = {
    0x30, 0x82, HI(SOFT_BODY_LEN), LO(SOFT_BODY_LEN),
    HEAD(F_EXTS_TAG, 0xA3, EXTS_TAG_LEN + 1u),
    HEAD(F_EXTS_SEQ, 0x30, EXTS_SEQ_LEN + 1u),
    0x30, 0x1F, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x15,
    0x30, 0x13, 0x87, 0x02, 0x06, 0x40,
    /* vendorInfo: RootTypeVendorInfo's software OID, 1.3.6.1.4.1.29377.101.24.2 */
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x02
};

#define SOFT_TBS_HDR_LEN 4u                          /* 30 82 hi lo */
#define SOFT_TCB_EXT_LEN (TFW_ALIAS_V3_EXTS_HEADS_LEN + 33u) /* [3], SEQUENCE OF, DiceTcbInfo */
_Static_assert(sizeof tfw_alias_tmpl_soft_prefix
                   == SOFT_TBS_HDR_LEN + SOFT_TCB_EXT_LEN,
               "the software root's template changed size");
_Static_assert(sizeof tfw_alias_tmpl_soft_prefix == TFW_ALIAS_SOFT_PREFIX_LEN,
               "the software root's prefix initializer is not TFW_ALIAS_SOFT_PREFIX_LEN bytes");
_Static_assert(TFW_ALIAS_SOFT_TBS_LEN - 4u == SOFT_BODY_LEN,
               "the software root's TBS length is stale");
/* The element's counterpart of SOFT_TCB_EXT_LEN ends where the evidence
 * Extension begins; the software root's replaces exactly those bytes. */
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
    TFW_ALIAS_CLAIMS_STEPS,
    /* Certificate.signatureAlgorithm */
    { S_TBS(TFW_TMPL_PGM), TBS_OFF_SIG_ALG, SIG_ALG_LEN }
};

_Static_assert(sizeof tfw_alias_tmpl_soft_steps / sizeof tfw_alias_tmpl_soft_steps[0]
                   == TFW_ALIAS_SOFT_CERT_STEPS,
               "the software root's step count changed");

/* The security-event record's digest as the last mint took it, in an image
 * that keeps the record (TFW_ALIAS_V3_HSM): a page request and ATTEST_CSR
 * re-encode the claims set from it, as version 2's template does. In any other
 * image the constant leaves out every use of it and of tfw_hsm_claims_dsd,
 * whose file that image does not link. */
static uint8_t dsd[TFW_HSM_DSD_LEN];

/* What the mint takes beyond the parts (the layers and hwmodel are parts,
 * kept by tfw_alias_tmpl_measure below): the record's digest, once per
 * certificate. A record that cannot be read refuses the mint with its status
 * and leaves dsd as the last mint took it (alias_tmpl_v2.c says why nothing
 * moves the record under the read). */
tfw_status_t tfw_alias_tmpl_take(void)
{
    tfw_status_t st = TFW_OK;

    if (TFW_ALIAS_V3_HSM != 0u) {
        uint8_t taken[TFW_HSM_DSD_LEN];

        st = tfw_hsm_claims_dsd(taken);
        if (st == TFW_OK) {
            memcpy(dsd, taken, sizeof dsd);
        }
    }
    return st;
}

/* Version 3's layers and root, kept for the same reason alias.c keeps the
 * measurement: the firmware's hash, the application's evidence (zeros when it
 * supplies none) and hwmodel, as the mint took them, so a page and ATTEST_CSR
 * re-encode the values the certificate was signed over. */
_Static_assert(TFW_APP_EVIDENCE_LEN == TFW_SHA256_LEN,
               "the application's evidence is not one 32-byte layer hash");
static uint8_t layer_fw[TFW_SHA256_LEN];
static uint8_t layer_app[TFW_SHA256_LEN];
static uint8_t hwmodel[TFW_ALIAS_HWMODEL_LEN];

/* The layers are each their own: "fw" the firmware's hash, "app" the
 * evidence, or 32 zero bytes when it supplies none -- a value that never
 * matches a reference digest (ADR decision 2), where the firmware's hash in
 * its place would pass for the application's. The measurement is
 * tfw_attest_measurement's, from the same one read of the evidence. */
void tfw_alias_tmpl_measure(uint8_t out[TFW_SHA256_LEN])
{
    memcpy(layer_fw, tfw_attest_fw_hash(), sizeof layer_fw);
    if (tfw_app_runner_evidence(layer_app) == TFW_OK) {
        memcpy(out, layer_app, sizeof layer_app);
    } else {
        memset(layer_app, 0, sizeof layer_app);
        memcpy(out, layer_fw, sizeof layer_fw);
    }
    tfw_alias_hwmodel(tfw_crypto_tier(), hwmodel);
}

void tfw_alias_tmpl_layers(struct tfw_alias_parts *p)
{
    p->layer_fw  = layer_fw;
    p->layer_app = layer_app;
    p->layer_s   = NULL;
    p->hwmodel   = hwmodel;
}

void tfw_alias_tmpl_reset(void)
{
    memset(layer_fw, 0, sizeof layer_fw);
    memset(layer_app, 0, sizeof layer_app);
    memset(hwmodel, 0, sizeof hwmodel);
}

/* The image's reference tag-id and software version (alias_v3_id.h), in
 * flash as the encoder reads them. Declared []: an empty or short tag-id list
 * (a generator that printed nothing) would otherwise be zero-filled to sixteen
 * bytes and ship an all-zero tag-id. */
static const uint8_t v3_tag_id[] TFW_PROGMEM = { TFW_ALIAS_V3_TAG_ID };
_Static_assert(sizeof v3_tag_id == TFW_UCCS_V3_TAG_ID_LEN,
               "the build's tag-id initializer is not sixteen bytes");
static const uint8_t v3_sw_version[] TFW_PROGMEM = TFW_ALIAS_V3_SW_VERSION;
_Static_assert(sizeof v3_sw_version - 1u == TFW_ALIAS_V3_SW_VERSION_LEN,
               "the id header's version is not the layout header's length");

/* The application's layer goes to the encoder only in an image whose layer
 * set has it; an image without one encodes "fw" alone whatever p holds. A
 * two-layer image handed no application layer encodes the one-layer set, and
 * tfw_alias_sources refuses its length. A certificate whose layer set has "s"
 * is refused here when the secure image's hash is missing: zeros or another
 * layer's hash in its place would vouch for an image nobody measured. */
tfw_status_t tfw_alias_tmpl_claims(uint8_t *out, uint16_t cap, uint16_t *len,
                                   const struct tfw_alias_parts *p)
{
    tfw_uccs_v3_t  v3;
    tfw_writer16_t w16;
    tfw_status_t   st;

    if (TFW_ALIAS_V3_LAYER_S && (p->layer_fw == NULL || p->layer_s == NULL)) {
        *len = 0u;
        return TFW_ERR_BAD_STATE;
    }
    v3.nonce          = p->nonce;
    v3.nonce_len      = TFW_ALIAS_NONCE_LEN;
    v3.ueid           = p->ueid;
    v3.hwmodel        = p->hwmodel;
    v3.tag_id         = v3_tag_id;
    v3.sw_version     = v3_sw_version;
    v3.sw_version_len = (uint8_t)TFW_ALIAS_V3_SW_VERSION_LEN;
    v3.fw_hash        = p->layer_fw;
    v3.app_hash       = TFW_ALIAS_V3_LAYER_APP ? p->layer_app : NULL;
    v3.s_hash         = TFW_ALIAS_V3_LAYER_S ? p->layer_s : NULL;
    v3.dsd            = TFW_ALIAS_V3_HSM ? dsd : NULL;
    /* The encoder writes through the 16-bit writer: the set may pass 255
     * bytes (claims-layout ADR decision 4). */
    tfw_writer16_init(&w16, out, cap);
    st   = tfw_uccs_encode_v3(&w16, &v3);
    *len = tfw_writer16_len(&w16);
    return st;
}
