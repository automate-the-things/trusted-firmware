/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The version-3 alias certificate's DER heads with a longer software version
 * (#1644): the claims set grows with the version, and each head around it
 * takes the form its length needs, 81 under 256 bytes and 82 from 256
 * (alias_tmpl_v3_der.h). Built twice by mk/host.mk against
 * testdata/alias-v3-id-long, whose 43-character version puts every head
 * around the claims set in the 82 form under "fw" and "app"
 * (test_alias_v3_forms) and only the extensions [3] and SEQUENCE OF under
 * "fw" alone (test_alias_v3_forms_fw), and twice against
 * testdata/alias-v3-id-xl, whose 120-character version takes the claims set
 * itself past 255 bytes under both sets (test_alias_v3_forms_xl{,_fw}),
 * which the template copies in two steps. The test walks the certificate as DER:
 * every length minimal and each element ending where its parent does.
 */
#include <string.h>
#include "unity.h"
#include "csr.h"
#include "alias.h"
#include "alias_tmpl.h"
#include "alias_v3_id.h"
#include "attest.h"
#include "uccs_vectors.h"
#include "vectors.h"
#include "tfw/app.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "tfw/boot.h"
#include "tfw/types.h"

tfw_ms_t tfw_hal_millis(void) { return 0u; }

tfw_status_t tfw_app_runner_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

tfw_status_t tfw_hal_eeprom_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    (void)addr;
    memset(buf, 0, len);
    return TFW_OK;
}

tfw_status_t tfw_hal_nvm_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    return tfw_hal_eeprom_read(addr, buf, len);
}

static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];

uint8_t *tfw_hal_handoff_block(void)
{
    return test_handoff;
}

static const uint8_t NONCE[]   = TFWV_UCCS_NONCE;
static const uint8_t UEID[]    = TFWV_UCCS_UEID;
static const uint8_t FWHASH[]  = TFWV_UCCS_FWHASH;
static const uint8_t APPHASH[] = TFWV_UCCS_APPHASH;
static const uint8_t HWMODEL[] = TFWV_UCCS_HWMODEL;
static const uint8_t PUBKEY[]  = TFWV_ALIAS_PUBKEY;
static const uint8_t SIG[]     = TFWV_ALIAS_CERT_SIG;

#define DOC_MAX 1024u

void setUp(void) {}
void tearDown(void) {}

static tfw_alias_parts_t pinned(uint8_t tier)
{
    tfw_alias_parts_t p;
    p.nonce     = NONCE;
    p.ueid      = UEID;
    p.fw_hash   = FWHASH;
    p.layer_fw  = FWHASH;
    p.layer_app = APPHASH;
    p.hwmodel   = HWMODEL;
    p.pubkey    = PUBKEY;
    p.sig       = SIG;
    p.tier      = tier;
    return p;
}

static uint16_t collect_cert(const tfw_alias_parts_t *p, uint8_t *dst)
{
    uint16_t total = 0u, off = 0u;
    uint8_t  got   = 0u;

    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cert(p, off, &dst[off],
                                               TFW_ALIAS_PAGE, &total, &got));
        TEST_ASSERT_TRUE(got > 0u);
        off = (uint16_t)(off + got);
    } while (off < total);
    TEST_ASSERT_TRUE(total <= DOC_MAX);
    return total;
}

/* The DER element at off, which must end by end: tag checked, length in its
 * minimal form (X.690 10.1). Its content's offset; its length in *len. */
static uint16_t tlv(const uint8_t *d, uint16_t off, uint16_t end, uint8_t tag,
                    uint16_t *len)
{
    uint16_t hdr, n;

    TEST_ASSERT_TRUE((uint32_t)off + 2u <= end);
    TEST_ASSERT_EQUAL_HEX8(tag, d[off]);
    if (d[off + 1u] < 0x80u) {
        hdr = 2u;
        n   = d[off + 1u];
    } else if (d[off + 1u] == 0x81u) {
        hdr = 3u;
        n   = d[off + 2u];
        TEST_ASSERT_TRUE_MESSAGE(n >= 0x80u, "an 81 head under 128 bytes");
    } else {
        TEST_ASSERT_EQUAL_HEX8(0x82u, d[off + 1u]);
        hdr = 4u;
        n   = (uint16_t)(((uint16_t)d[off + 2u] << 8) | d[off + 3u]);
        TEST_ASSERT_TRUE_MESSAGE(n > 0xFFu, "an 82 head under 256 bytes");
    }
    TEST_ASSERT_TRUE((uint32_t)off + hdr + n <= end);
    *len = n;
    return (uint16_t)(off + hdr);
}

/* Past the element at off, whatever its tag. */
static uint16_t skip(const uint8_t *d, uint16_t off, uint16_t end)
{
    uint16_t n;
    uint16_t c = tlv(d, off, end, d[off], &n);

    return (uint16_t)(c + n);
}

/* Down the certificate to the claims set, each element ending at its
 * parent's end, and each evidence head in the form the build chose. The
 * claims set's offset. */
static uint16_t walk(const uint8_t *d, uint16_t n, uint16_t tbs_len)
{
    uint16_t len, at, tbs_end, exts_end, seq_end, ext_end, oct_end, ue_end;

    at = tlv(d, 0u, n, 0x30u, &len);                     /* Certificate */
    TEST_ASSERT_EQUAL_UINT16(n, at + len);
    at = tlv(d, at, n, 0x30u, &len);                     /* TBSCertificate */
    TEST_ASSERT_EQUAL_UINT16(tbs_len - 4u, len);
    tbs_end = (uint16_t)(at + len);
    while (d[at] != 0xA3u) {                             /* to extensions [3] */
        at = skip(d, at, tbs_end);
    }
    TEST_ASSERT_EQUAL_HEX8(0x80u + TFW_ALIAS_V3_F_EXTS_TAG, d[at + 1u]);
    at       = tlv(d, at, tbs_end, 0xA3u, &len);
    exts_end = (uint16_t)(at + len);
    TEST_ASSERT_EQUAL_UINT16(tbs_end, exts_end);
    TEST_ASSERT_EQUAL_HEX8(0x80u + TFW_ALIAS_V3_F_EXTS_SEQ, d[at + 1u]);
    at      = tlv(d, at, exts_end, 0x30u, &len);         /* SEQUENCE OF */
    seq_end = (uint16_t)(at + len);
    TEST_ASSERT_EQUAL_UINT16(exts_end, seq_end);
    at = skip(d, at, seq_end);                           /* DiceTcbInfo */
    TEST_ASSERT_EQUAL_HEX8(0x80u + TFW_ALIAS_V3_F_EVID_EXT, d[at + 1u]);
    at      = tlv(d, at, seq_end, 0x30u, &len);          /* the evidence */
    ext_end = (uint16_t)(at + len);
    TEST_ASSERT_EQUAL_UINT16(seq_end, ext_end);
    at = skip(d, at, ext_end);                           /* its OID */
    at = skip(d, at, ext_end);                           /* critical */
    TEST_ASSERT_EQUAL_HEX8(0x80u + TFW_ALIAS_V3_F_EVID_OCT, d[at + 1u]);
    at      = tlv(d, at, ext_end, 0x04u, &len);          /* extnValue */
    oct_end = (uint16_t)(at + len);
    TEST_ASSERT_EQUAL_UINT16(ext_end, oct_end);
    TEST_ASSERT_EQUAL_HEX8(0x80u + TFW_ALIAS_V3_F_UCCS, d[at + 1u]);
    at     = tlv(d, at, oct_end, 0x30u, &len);           /* UccsEvidence */
    ue_end = (uint16_t)(at + len);
    TEST_ASSERT_EQUAL_UINT16(oct_end, ue_end);
    TEST_ASSERT_EQUAL_HEX8(0x80u + TFW_ALIAS_V3_F_CLAIMS, d[at + 1u]);
    at = tlv(d, at, ue_end, 0x04u, &len);                /* the claims set */
    TEST_ASSERT_EQUAL_UINT16(TFW_ALIAS_CLAIMS_LEN, len);
    TEST_ASSERT_EQUAL_UINT16(ue_end, at + len);
    /* signatureAlgorithm and signatureValue follow the TBS. */
    at = skip(d, tbs_end, n);
    TEST_ASSERT_EQUAL_UINT16(n, skip(d, at, n));
    return (uint16_t)(ue_end - len);
}

/* Where the document carries these bytes, or -1. */
static int find(const uint8_t *doc, uint16_t n, const uint8_t *x, uint16_t xn)
{
    uint16_t i;

    for (i = 0u; (uint16_t)(i + xn) <= n; i++) {
        if (memcmp(&doc[i], x, xn) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* The form a head takes for its content length: 81 to 255, 82 past it. */
static unsigned form_for(uint16_t n)
{
    return n > 0xFFu ? 2u : 1u;
}

/* The build chose the 82 form exactly where this layer set's lengths pass
 * 255, each length counting the heads inside it. The fixture's version is
 * TFWT_V3_VERSION_LEN (mk/host.mk): 43 puts every head around the claims set
 * in the 82 form under "fw" and "app" and the two outer ones under "fw"
 * alone, the claims set's own in the 81; 120 takes the claims set past 255
 * (TFWT_V3_PAST_255), so every head, its own too, is 82. */
static void test_the_fixture_takes_heads_past_the_81_form(void)
{
    uint16_t claims = (uint16_t)TFW_ALIAS_CLAIMS_LEN;
    uint16_t uccs   = (uint16_t)(2u + TFW_ALIAS_V3_F_CLAIMS + claims);
    uint16_t oct    = (uint16_t)(2u + TFW_ALIAS_V3_F_UCCS + uccs);
    uint16_t ext    = (uint16_t)(8u + 3u + 2u + TFW_ALIAS_V3_F_EVID_OCT + oct);
    uint16_t seq    = (uint16_t)(32u + 2u + TFW_ALIAS_V3_F_EVID_EXT + ext);
    uint16_t tag    = (uint16_t)(2u + TFW_ALIAS_V3_F_EXTS_SEQ + seq);

    TEST_ASSERT_EQUAL_UINT(TFWT_V3_VERSION_LEN, TFW_ALIAS_V3_SW_VERSION_LEN);
    TEST_ASSERT_EQUAL_UINT(TFWT_V3_PAST_255, claims > 0xFFu);
    TEST_ASSERT_EQUAL_UINT(form_for(claims), TFW_ALIAS_V3_F_CLAIMS);
    TEST_ASSERT_EQUAL_UINT(form_for(uccs), TFW_ALIAS_V3_F_UCCS);
    TEST_ASSERT_EQUAL_UINT(form_for(oct), TFW_ALIAS_V3_F_EVID_OCT);
    TEST_ASSERT_EQUAL_UINT(form_for(ext), TFW_ALIAS_V3_F_EVID_EXT);
    TEST_ASSERT_EQUAL_UINT(form_for(seq), TFW_ALIAS_V3_F_EXTS_SEQ);
    TEST_ASSERT_EQUAL_UINT(form_for(tag), TFW_ALIAS_V3_F_EXTS_TAG);
    TEST_ASSERT_EQUAL_UINT(2u, TFW_ALIAS_V3_F_EXTS_TAG);
    TEST_ASSERT_EQUAL_UINT(2u, TFW_ALIAS_V3_F_EXTS_SEQ);
}

/* The claims set the certificate carries is the encoder's, byte for byte,
 * past byte 255 too, and ends with the version's text string: the version's
 * CBOR head, then its bytes, then the evidence CoSWID's layers. */
static void test_the_claims_set_is_the_encoders_whole(void)
{
    tfw_alias_parts_t p = pinned(TFW_CRYPTO_SECURE_ELEMENT);
    static uint8_t    cert[DOC_MAX];
    static uint8_t    claims[TFW_ALIAS_CLAIMS_LEN + 1u];
    static const uint8_t vhead[] = { 0x78u, (uint8_t)TFW_ALIAS_V3_SW_VERSION_LEN };
    uint16_t          n = collect_cert(&p, cert);
    uint16_t          at = walk(cert, n, TFW_ALIAS_TBS_LEN);
    uint16_t          len = 0u;
    int               v;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_claims(claims, sizeof claims, &len, &p));
    TEST_ASSERT_EQUAL_UINT16(TFW_ALIAS_CLAIMS_LEN, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(claims, &cert[at], TFW_ALIAS_CLAIMS_LEN);
    v = find(claims, len, vhead, sizeof vhead);
    TEST_ASSERT_TRUE(v >= 0);
    TEST_ASSERT_EQUAL_MEMORY(TFW_ALIAS_V3_SW_VERSION, &claims[v + 2],
                             TFW_ALIAS_V3_SW_VERSION_LEN);
    /* One byte short of the set refuses rather than truncates. */
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG,
                      tfw_alias_tmpl_claims(claims, TFW_ALIAS_CLAIMS_LEN - 1u, &len, &p));
}

/* The element root's certificate is DER to the claims set, which carries the
 * long version. */
static void test_the_certificate_is_der_with_the_longer_version(void)
{
    tfw_alias_parts_t p = pinned(TFW_CRYPTO_SECURE_ELEMENT);
    static uint8_t    got[DOC_MAX];
    uint16_t          n = collect_cert(&p, got);
    uint16_t          at = walk(got, n, TFW_ALIAS_TBS_LEN);

    TEST_ASSERT_EQUAL_UINT16(4u + TFW_ALIAS_TBS_LEN - TFW_ALIAS_CLAIMS_LEN, at);
    TEST_ASSERT_TRUE(find(&got[at], TFW_ALIAS_CLAIMS_LEN,
                          (const uint8_t *)TFW_ALIAS_V3_SW_VERSION,
                          (uint16_t)TFW_ALIAS_V3_SW_VERSION_LEN) >= 0);
}

/* The software root's, one byte longer in [3] and the SEQUENCE OF, in the
 * same forms, carries the same claims set. */
static void test_the_software_root_certificate_is_der_too(void)
{
    tfw_alias_parts_t p = pinned(TFW_CRYPTO_SECURE_ELEMENT);
    static uint8_t    hw[DOC_MAX], sw[DOC_MAX];
    uint16_t          hn = collect_cert(&p, hw);
    uint16_t          sn, hat, sat;

    p.tier = TFW_CRYPTO_SOFTWARE;
    sn     = collect_cert(&p, sw);
    TEST_ASSERT_EQUAL_UINT16(hn + 1u, sn);
    hat = walk(hw, hn, TFW_ALIAS_TBS_LEN);
    sat = walk(sw, sn, TFW_ALIAS_SOFT_TBS_LEN);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&hw[hat], &sw[sat], TFW_ALIAS_CLAIMS_LEN);
}

/* The possession CSR's CertificationRequestInfo is its length, and carries
 * the evidence Extension with the certificate's heads and claims set. */
static void test_the_csr_carries_the_longer_evidence(void)
{
    tfw_alias_parts_t p = pinned(TFW_CRYPTO_SECURE_ELEMENT);
    static uint8_t    cert[DOC_MAX], cri[DOC_MAX];
    uint16_t          n = collect_cert(&p, cert);
    uint16_t          total = 0u, off = 0u, len;
    uint8_t           got = 0u;
    uint16_t          ext = (uint16_t)(4u + TFW_ALIAS_TBS_OFF_UCCS_EXT);

    (void)n;
    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri(&p, off, &cri[off], 60u, &total, &got));
        off = (uint16_t)(off + got);
    } while (off < total);
    TEST_ASSERT_EQUAL_UINT16(TFW_CSR_CRI_LEN, total);
    (void)tlv(cri, 0u, total, 0x30u, &len);
    TEST_ASSERT_EQUAL_UINT16(total - 4u, len);
    TEST_ASSERT_TRUE(find(cri, total, &cert[ext],
                          (uint16_t)(TFW_ALIAS_TBS_UCCS_EXT_LEN + TFW_ALIAS_CLAIMS_LEN)) >= 0);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_fixture_takes_heads_past_the_81_form);
    RUN_TEST(test_the_certificate_is_der_with_the_longer_version);
    RUN_TEST(test_the_claims_set_is_the_encoders_whole);
    RUN_TEST(test_the_software_root_certificate_is_der_too);
    RUN_TEST(test_the_csr_carries_the_longer_evidence);
    return UNITY_END();
}
