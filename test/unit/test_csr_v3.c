/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The version-3 alias certificate and ATTEST_CSR (#1555, docs/plans/1555.md
 * slice 3): the mint fills the layers ("fw", and "app" when the image has
 * one), oemid and hwmodel through alias_tmpl_v3.c. Built twice by
 * mk/host.mk, once per layer set: test_csr_v3 against alias_tmpl_v3_app.h
 * ("fw" and "app", the 82-form extensions) and test_csr_v3_fw against
 * alias_tmpl_v3.h ("fw" alone). The certificate is pinned to the layer set's
 * TFWV_ALIAS_V3_*_CERT, its claims set to slice 2's TFWV_UCCS_V3_* vector.
 */
#include <string.h>
#include "unity.h"
#include "csr.h"
#include "alias.h"
#include "alias_tmpl.h"
#include "attest.h"
#include "uccs_v3.h"
#include "uccs_vectors.h"
#include "vectors.h"
#include "atecc608a_model.h"
#include "tfw/app.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/protocol.h"
#include "tfw/types.h"
#include "tfw/hal.h"
#include "tfw/boot.h"
#include "handoff.h"
#include "platform_id.h"
#include "sha256.h"

tfw_ms_t tfw_hal_millis(void) { return 0u; }

static const uint8_t APPHASH[] = TFWV_UCCS_APPHASH;

/* The application: supplies TFWV_UCCS_APPHASH while app_on, none otherwise. */
static uint8_t app_on;

tfw_status_t tfw_app_runner_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    if (!app_on) {
        return TFW_ERR_UNSUPPORTED;
    }
    memcpy(out, APPHASH, TFW_APP_EVIDENCE_LEN);
    return TFW_OK;
}

static uint8_t test_eeprom[TFW_BOOT_EE_BLOCK_LEN];
static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];

tfw_status_t tfw_hal_eeprom_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    if ((uint16_t)(addr + len) > sizeof test_eeprom) { return TFW_ERR_RANGE; }
    memcpy(buf, &test_eeprom[addr], len);
    return TFW_OK;
}

tfw_status_t tfw_hal_nvm_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    return tfw_hal_eeprom_read(addr, buf, len);
}

uint8_t *tfw_hal_handoff_block(void)
{
    return test_handoff;
}

static const uint8_t NONCE[]   = TFWV_UCCS_NONCE;
static const uint8_t UEID[]    = TFWV_UCCS_UEID;
static const uint8_t FWHASH[]  = TFWV_UCCS_FWHASH;
static const uint8_t HWMODEL[] = TFWV_UCCS_HWMODEL;
static const uint8_t PUBKEY[]  = TFWV_ALIAS_PUBKEY;
static const uint8_t SIG[]     = TFWV_ALIAS_CERT_SIG;
static const uint8_t UCCS_FW[]    = TFWV_UCCS_V3_FW;
static const uint8_t UCCS_APP[]   = TFWV_UCCS_V3_FW_APP;
static const uint8_t CERT_FW[]    = TFWV_ALIAS_V3_FW_CERT;
static const uint8_t CERT_APP[]   = TFWV_ALIAS_V3_FW_APP_CERT;
static const uint8_t TBSDIG_FW[]  = TFWV_ALIAS_V3_FW_TBS_DIGEST;
static const uint8_t TBSDIG_APP[] = TFWV_ALIAS_V3_FW_APP_TBS_DIGEST;

/* This build's layer set and its vectors. */
#define HAS_APP   (TFW_ALIAS_V3_LAYER_APP != 0u)
#define UCCS      (HAS_APP ? UCCS_APP : UCCS_FW)
#define UCCS_LEN  ((uint16_t)(HAS_APP ? TFWV_UCCS_V3_FW_APP_LEN : TFWV_UCCS_V3_FW_LEN))
#define CERT      (HAS_APP ? CERT_APP : CERT_FW)
#define CERT_LEN  ((uint16_t)(HAS_APP ? TFWV_ALIAS_V3_FW_APP_CERT_LEN : TFWV_ALIAS_V3_FW_CERT_LEN))
#define TBSDIG    (HAS_APP ? TBSDIG_APP : TBSDIG_FW)

/* The extensions [3] in the certificate: its 4-byte head, then the TBS's
 * prefix up to the end of the public key. */
#define CERT_OFF_EXTS (4u + 139u + TFW_ALIAS_POINT_LEN)

#define DOC_MAX 768u

void setUp(void)
{
    app_on = 0u;
    tfw_model_reset();
    tfw_attest_reset_state();
    tfw_alias_reset_state();
    memset(test_eeprom, 0, sizeof test_eeprom);
    memset(test_handoff, 0, sizeof test_handoff);
    tfw_platform_id_init();
    tfw_boot_handoff_init();
    tfw_crypto_init();
}

void tearDown(void) {}

static void provision(void)
{
    tfw_model_provision();
    tfw_crypto_init();
}

static tfw_alias_parts_t pinned(void)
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
    p.tier      = TFW_CRYPTO_SECURE_ELEMENT;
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
    TEST_ASSERT_EQUAL_UINT16(total, off);
    return total;
}

static uint16_t collect_cri(const tfw_alias_parts_t *p, uint8_t *dst)
{
    uint16_t total = 0u, off = 0u;
    uint8_t  got   = 0u;

    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri(p, off, &dst[off], 60u, &total, &got));
        TEST_ASSERT_TRUE(got > 0u);
        off = (uint16_t)(off + got);
    } while (off < total);
    TEST_ASSERT_EQUAL_UINT16(total, off);
    return total;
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

/* ATTEST_CERT for the nonce, every page. The certificate's length. */
static uint16_t mint(const uint8_t *nonce, uint8_t *cert)
{
    static uint8_t in[TFW_ALIAS_NONCE_LEN];
    uint8_t        out[TFW_MAX_PAYLOAD];
    uint16_t       total = 0u, got = 0u;
    uint8_t        page  = 0u;
    tfw_reader_t   r;
    tfw_writer_t   w;

    memcpy(in, nonce, sizeof in);
    tfw_reader_init(&r, in, sizeof in);
    do {
        uint8_t len;

        tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cmd(&r, &w));
        len   = (uint8_t)(tfw_writer_len(&w) - 3u);
        total = (uint16_t)((uint32_t)out[1] | ((uint32_t)out[2] << 8));
        memcpy(&cert[got], &out[3], len);
        got = (uint16_t)(got + len);
        page++;
        tfw_reader_init(&r, &page, 1u);
    } while (got < total);
    return total;
}

static void test_the_v3_certificate_is_the_bytes_the_vector_pins(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          got[DOC_MAX];
    uint8_t          d[TFW_SHA256_LEN];

    TEST_ASSERT_EQUAL_UINT16(CERT_LEN, collect_cert(&p, got));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(CERT, got, CERT_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, d));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(TBSDIG, d, TFW_SHA256_LEN);
}

/* The claims set inside is slice 2's vector for the layer set, byte for
 * byte, and sits last in the TBS. */
static void test_the_claims_inside_are_the_slice_2_vector(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          got[DOC_MAX];
    uint16_t         n = collect_cert(&p, got);
    int              at = find(got, n, UCCS, UCCS_LEN);

    TEST_ASSERT_EQUAL_UINT16(UCCS_LEN, TFW_ALIAS_CLAIMS_LEN);
    TEST_ASSERT_EQUAL_UINT16(UCCS_LEN, TFW_UCCS_V3_LEN(HAS_APP, 0u, TFWV_UCCS_V3_SWVER_LEN));
    TEST_ASSERT_EQUAL_INT(4 + (int)TFW_ALIAS_TBS_LEN - (int)UCCS_LEN, at);
    /* The one-layer set never carries the application's hash. */
    TEST_ASSERT_EQUAL(HAS_APP, find(got, n, APPHASH, TFW_SHA256_LEN) >= 0);
}

/* The two heads the layer set decides: under "fw" and "app" the extensions
 * [3] and the SEQUENCE OF pass 255 bytes and are 0x82 heads; under "fw"
 * alone both stay 0x81. The TBS is 0x82 under both. */
static void test_the_extension_heads_are_in_the_layer_sets_form(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          got[DOC_MAX];
    uint16_t         tbs_body = (uint16_t)(TFW_ALIAS_TBS_LEN - 4u);
    uint16_t         seq, tag;

    (void)collect_cert(&p, got);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){ 0x30, 0x82,
                                     (uint8_t)(tbs_body >> 8), (uint8_t)tbs_body }),
                                 &got[4], 4u);
    TEST_ASSERT_EQUAL_HEX8(0xA3u, got[CERT_OFF_EXTS]);
    if (HAS_APP) {
        tag = (uint16_t)(((uint16_t)got[CERT_OFF_EXTS + 2u] << 8) | got[CERT_OFF_EXTS + 3u]);
        seq = (uint16_t)(((uint16_t)got[CERT_OFF_EXTS + 6u] << 8) | got[CERT_OFF_EXTS + 7u]);
        TEST_ASSERT_EQUAL_HEX8(0x82u, got[CERT_OFF_EXTS + 1u]);
        TEST_ASSERT_EQUAL_HEX8(0x30u, got[CERT_OFF_EXTS + 4u]);
        TEST_ASSERT_EQUAL_HEX8(0x82u, got[CERT_OFF_EXTS + 5u]);
        TEST_ASSERT_EQUAL_UINT16(0x0112u, tag);
        TEST_ASSERT_EQUAL_UINT16(0x010Eu, seq);
        TEST_ASSERT_EQUAL_UINT16(4u + seq, tag);
    } else {
        TEST_ASSERT_EQUAL_HEX8(0x81u, got[CERT_OFF_EXTS + 1u]);
        TEST_ASSERT_EQUAL_HEX8(0xE4u, got[CERT_OFF_EXTS + 2u]);
        TEST_ASSERT_EQUAL_HEX8(0x30u, got[CERT_OFF_EXTS + 3u]);
        TEST_ASSERT_EQUAL_HEX8(0x81u, got[CERT_OFF_EXTS + 4u]);
        TEST_ASSERT_EQUAL_HEX8(0xE1u, got[CERT_OFF_EXTS + 5u]);
    }
}

/* A writer one byte short of the set refuses; a two-layer image handed no
 * application layer encodes the one-layer set, and the mint refuses its
 * length rather than describe one document and carry another. */
static void test_a_short_buffer_and_a_missing_layer_are_refused(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          buf[TFW_ALIAS_CLAIMS_LEN];
    uint8_t          d[TFW_SHA256_LEN];
    uint16_t         len = 0u;

    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG,
                      tfw_alias_tmpl_claims(buf, TFW_ALIAS_CLAIMS_LEN - 1u, &len, &p));

    p.layer_app = NULL;
    TEST_ASSERT_EQUAL(HAS_APP ? TFW_ERR_INTERNAL : TFW_OK, tfw_alias_tbs_digest(&p, d));
}

/* The software root's certificate: its [3] and SEQUENCE OF one byte longer,
 * in the same form, and the claims set unchanged. */
static void test_the_software_root_certificate_carries_the_same_claims(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          got[DOC_MAX];
    uint16_t         n;

    p.tier = TFW_CRYPTO_SOFTWARE;
    n = collect_cert(&p, got);
    TEST_ASSERT_EQUAL_UINT16(CERT_LEN + 1u, n);
    TEST_ASSERT_EQUAL_INT(4 + (int)TFW_ALIAS_SOFT_TBS_LEN - (int)UCCS_LEN,
                          find(got, n, UCCS, UCCS_LEN));
    TEST_ASSERT_EQUAL_HEX8(HAS_APP ? 0x82u : 0x81u, got[CERT_OFF_EXTS + 1u]);
}

/* The command path: the mint fills "fw" with the firmware measurement, "app"
 * with the application's evidence, hwmodel with the board and root, and the
 * TBS it pages out is the one the kept parts build. */
static void test_the_mint_fills_the_layers_and_the_root(void)
{
    static uint8_t   cert[DOC_MAX];
    uint8_t          want_hw[TFW_ALIAS_HWMODEL_LEN], sw_hw[TFW_ALIAS_HWMODEL_LEN];
    uint8_t          d_paged[TFW_SHA256_LEN], d_built[TFW_SHA256_LEN];
    uint8_t          other[TFW_ALIAS_NONCE_LEN];
    uint16_t         n;
    tfw_alias_parts_t p;

    _Static_assert(sizeof NONCE >= TFW_ALIAS_NONCE_LEN, "the test nonce is shorter than the alias nonce");
    provision();
    app_on = 1u;
    n = mint(NONCE, cert);
    /* The live signature's DER length varies; the outer head counts it. */
    TEST_ASSERT_EQUAL_UINT16((uint16_t)(n - 4u), (uint16_t)(((uint16_t)cert[2] << 8) | cert[3]));
    TEST_ASSERT_TRUE(n > 4u + TFW_ALIAS_TBS_LEN);

    memset(&p, 0, sizeof p);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_layers_for(NONCE, &p));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tfw_attest_fw_hash(), p.layer_fw, TFW_SHA256_LEN);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(APPHASH, p.layer_app, TFW_SHA256_LEN);
    tfw_alias_hwmodel(TFW_CRYPTO_SECURE_ELEMENT, want_hw);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want_hw, p.hwmodel, TFW_ALIAS_HWMODEL_LEN);
    /* The go-xkms EAT profile's 3 bytes: the host board profile's
     * TFW_HWMODEL_BOARD big-endian, then the tier; never TFW_BOARD_ID. */
    TEST_ASSERT_EQUAL_UINT(3u, TFW_ALIAS_HWMODEL_LEN);
    TEST_ASSERT_TRUE(TFW_HWMODEL_BOARD >= 1u);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(TFW_HWMODEL_BOARD >> 8), want_hw[0]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(TFW_HWMODEL_BOARD & 0xFFu), want_hw[1]);
    TEST_ASSERT_EQUAL_HEX8(TFW_CRYPTO_SECURE_ELEMENT, want_hw[2]);
    /* The host board's number is 0x0002, the secure element's tier 2, so
     * the bytes above pass a swap of the low board byte and the tier; the
     * software tier tells them apart. */
    tfw_alias_hwmodel(TFW_CRYPTO_SOFTWARE, sw_hw);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(TFW_HWMODEL_BOARD >> 8), sw_hw[0]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(TFW_HWMODEL_BOARD & 0xFFu), sw_hw[1]);
    TEST_ASSERT_EQUAL_HEX8(TFW_CRYPTO_SOFTWARE, sw_hw[2]);
    /* The claim with its key: 19 01 03 43 <b0> <b1> <tier>. */
    TEST_ASSERT_TRUE(find(cert, n, (const uint8_t[]){ 0x19, 0x01, 0x03, 0x43, want_hw[0], want_hw[1],
                                                      TFW_CRYPTO_SECURE_ELEMENT }, 7u) >= 0);
    /* oemid, PEN 29377: 19 01 02 19 72 C1. */
    TEST_ASSERT_TRUE(find(cert, n, (const uint8_t[]){ 0x19, 0x01, 0x02, 0x19, 0x72, 0xC1 }, 6u) >= 0);
    TEST_ASSERT_EQUAL(HAS_APP, find(cert, n, APPHASH, TFW_SHA256_LEN) >= 0);

    p.nonce   = NONCE;
    p.ueid    = tfw_attest_device_id();
    p.pubkey  = tfw_model_deviceid_public();
    p.sig     = NULL;
    p.tier    = TFW_CRYPTO_SECURE_ELEMENT;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, d_built));
    tfw_sha256(&cert[4], TFW_ALIAS_TBS_LEN, d_paged);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(d_built, d_paged, TFW_SHA256_LEN);

    /* Another nonce, of the nonce's full length, has no layers behind it. */
    memcpy(other, NONCE, sizeof other);
    other[TFW_ALIAS_NONCE_LEN - 1u] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, tfw_alias_layers_for(other, &p));
}

/* An application that supplies no evidence: its layer is 32 zero bytes,
 * never the firmware's hash in its place. */
static void test_an_application_with_no_evidence_is_a_zero_layer(void)
{
    static uint8_t   cert[DOC_MAX];
    static const uint8_t zeros[TFW_SHA256_LEN];
    tfw_alias_parts_t p;

    provision();
    (void)mint(NONCE, cert);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_layers_for(NONCE, &p));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(zeros, p.layer_app, TFW_SHA256_LEN);
}

/* ATTEST_CSR signs the request over the claims set the certificate carried:
 * the layers the mint kept, even after the application's evidence moved. */
static void test_the_csr_carries_the_claims_the_certificate_carried(void)
{
    static uint8_t   cert[DOC_MAX];
    uint8_t          cri[DOC_MAX];
    uint8_t          fw[TFW_SHA256_LEN];
    uint8_t          out[TFW_MAX_PAYLOAD];
    uint8_t          digest[TFW_SHA256_LEN];
    uint16_t         n;
    tfw_reader_t     r;
    tfw_writer_t     w;
    tfw_alias_parts_t p;

    provision();
    app_on = 1u;
    n = mint(NONCE, cert);
    app_on = 0u;   /* the application moves on after the mint */

    tfw_reader_init(&r, NONCE, TFW_ALIAS_NONCE_LEN);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cmd(&r, &w));
    TEST_ASSERT_EQUAL_UINT8(TFW_SIG_LEN, tfw_writer_len(&w));

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_measurement_for(NONCE, fw));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_layers_for(NONCE, &p));
    p.nonce   = NONCE;
    p.ueid    = tfw_attest_device_id();
    p.fw_hash = fw;
    p.pubkey  = tfw_model_deviceid_public();
    p.sig     = NULL;
    p.tier    = TFW_CRYPTO_SECURE_ELEMENT;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri_digest(&p, digest));
    TEST_ASSERT_TRUE(tfw_model_p256_verify(p.pubkey, digest, out));

    /* The request carries the certificate's claims set, byte for byte. */
    TEST_ASSERT_EQUAL_UINT16(TFW_CSR_CRI_LEN, collect_cri(&p, cri));
    TEST_ASSERT_TRUE(find(cri, TFW_CSR_CRI_LEN,
                          &cert[4u + TFW_ALIAS_TBS_LEN - TFW_ALIAS_CLAIMS_LEN],
                          TFW_ALIAS_CLAIMS_LEN) >= 0);
    TEST_ASSERT_TRUE(n > TFW_ALIAS_TBS_LEN);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_v3_certificate_is_the_bytes_the_vector_pins);
    RUN_TEST(test_the_claims_inside_are_the_slice_2_vector);
    RUN_TEST(test_the_extension_heads_are_in_the_layer_sets_form);
    RUN_TEST(test_a_short_buffer_and_a_missing_layer_are_refused);
    RUN_TEST(test_the_software_root_certificate_carries_the_same_claims);
    RUN_TEST(test_the_mint_fills_the_layers_and_the_root);
    RUN_TEST(test_an_application_with_no_evidence_is_a_zero_layer);
    RUN_TEST(test_the_csr_carries_the_claims_the_certificate_carried);
    return UNITY_END();
}
