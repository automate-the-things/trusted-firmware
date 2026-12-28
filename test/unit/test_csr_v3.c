/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The version-3 alias certificate and ATTEST_CSR (#1555, docs/plans/1555.md
 * slice 3): the mint fills the layers ("fw", and "app" when the image has
 * one), oemid and hwmodel through alias_tmpl_v3.c. Built four times by
 * mk/host.mk, once per layer set: test_csr_v3 against alias_tmpl_v3_app.h
 * ("fw" and "app", the 82-form extensions) and test_csr_v3_fw against
 * alias_tmpl_v3.h ("fw" alone), and test_csr_v3_hsm and test_csr_v3_fw_hsm
 * against their _hsm counterparts, the image keeping the security-event
 * record. The certificate is pinned to the layer set's TFWV_ALIAS_V3_*_CERT,
 * its claims set to its TFWV_UCCS_V3_* vector.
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
#include "hsm_digest.h"
#include "hsm_record.h"
#include "hsm_store.h"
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

/* The security-event record's store, in RAM, with a head that can be made
 * unreadable and a count of its reads. */
static tfw_hsm_store_head_t g_head;
static tfw_hsm_entry_t      g_slot[TFW_HSM_RECORD_MAX];
static tfw_status_t         g_head_get_st;
static uint16_t             g_head_reads;

tfw_status_t tfw_hsm_store_head_get(tfw_hsm_store_head_t *out)
{
    g_head_reads++;
    if (g_head_get_st != TFW_OK) {
        return g_head_get_st;
    }
    *out = g_head;
    return TFW_OK;
}

tfw_status_t tfw_hsm_store_head_put(const tfw_hsm_store_head_t *head)
{
    g_head = *head;
    return TFW_OK;
}

tfw_status_t tfw_hsm_store_get(uint8_t slot, tfw_hsm_entry_t *out)
{
    if (slot >= TFW_HSM_RECORD_MAX) {
        return TFW_ERR_RANGE;
    }
    *out = g_slot[slot];
    return TFW_OK;
}

tfw_status_t tfw_hsm_store_put(uint8_t slot, const tfw_hsm_entry_t *e)
{
    if (slot >= TFW_HSM_RECORD_MAX) {
        return TFW_ERR_RANGE;
    }
    g_slot[slot] = *e;
    return TFW_OK;
}

tfw_status_t tfw_hsm_store_erase(void)
{
    memset(&g_head, 0, sizeof g_head);
    memset(g_slot, 0, sizeof g_slot);
    return TFW_OK;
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
static const uint8_t UCCS_FW_HSM[]    = TFWV_UCCS_V3_FW_HSM;
static const uint8_t UCCS_APP_HSM[]   = TFWV_UCCS_V3_FW_APP_HSM;
static const uint8_t CERT_FW_HSM[]    = TFWV_ALIAS_V3_FW_HSM_CERT;
static const uint8_t CERT_APP_HSM[]   = TFWV_ALIAS_V3_FW_APP_HSM_CERT;
static const uint8_t TBSDIG_FW_HSM[]  = TFWV_ALIAS_V3_FW_HSM_TBS_DIGEST;
static const uint8_t TBSDIG_APP_HSM[] = TFWV_ALIAS_V3_FW_APP_HSM_TBS_DIGEST;

/* This build's layer set and its vectors. */
#define HAS_APP   (TFW_ALIAS_V3_LAYER_APP != 0u)
#define HAS_HSM   (TFW_ALIAS_V3_HSM != 0u)
#define PICK(fw, app, fw_hsm, app_hsm) \
    (HAS_HSM ? (HAS_APP ? (app_hsm) : (fw_hsm)) : (HAS_APP ? (app) : (fw)))
#define UCCS      PICK(UCCS_FW, UCCS_APP, UCCS_FW_HSM, UCCS_APP_HSM)
#define UCCS_LEN  ((uint16_t)PICK(TFWV_UCCS_V3_FW_LEN, TFWV_UCCS_V3_FW_APP_LEN, \
                                  TFWV_UCCS_V3_FW_HSM_LEN, TFWV_UCCS_V3_FW_APP_HSM_LEN))
#define CERT      PICK(CERT_FW, CERT_APP, CERT_FW_HSM, CERT_APP_HSM)
#define CERT_LEN  ((uint16_t)PICK(TFWV_ALIAS_V3_FW_CERT_LEN, TFWV_ALIAS_V3_FW_APP_CERT_LEN, \
                                  TFWV_ALIAS_V3_FW_HSM_CERT_LEN, TFWV_ALIAS_V3_FW_APP_HSM_CERT_LEN))
#define TBSDIG    PICK(TBSDIG_FW, TBSDIG_APP, TBSDIG_FW_HSM, TBSDIG_APP_HSM)
/* Whether the extensions [3] and the SEQUENCE OF pass 255 bytes. */
#define EXTS_82   (HAS_APP || HAS_HSM)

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
    g_head_get_st = TFW_OK;
    (void)tfw_hsm_store_erase();
    tfw_platform_id_init();
    tfw_boot_handoff_init();
    tfw_crypto_init();
    /* The erased record's digest, as the vectors are built over; nothing in
     * an image that keeps no record. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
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

/* One ATTEST_CERT, its page appended at *got. The certificate's length. */
static uint16_t cert_page(tfw_reader_t *r, uint8_t *cert, uint16_t *got)
{
    uint8_t      out[TFW_MAX_PAYLOAD];
    uint8_t      len;
    tfw_writer_t w;

    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cmd(r, &w));
    len = (uint8_t)(tfw_writer_len(&w) - 3u);
    memcpy(&cert[*got], &out[3], len);
    *got = (uint16_t)(*got + len);
    return (uint16_t)((uint32_t)out[1] | ((uint32_t)out[2] << 8));
}

/* ATTEST_CERT for the nonce: the mint, and page 0. */
static uint16_t mint_first(const uint8_t *nonce, uint8_t *cert, uint16_t *got)
{
    static uint8_t in[TFW_ALIAS_NONCE_LEN];
    tfw_reader_t   r;

    memcpy(in, nonce, sizeof in);
    tfw_reader_init(&r, in, sizeof in);
    *got = 0u;
    return cert_page(&r, cert, got);
}

/* The pages after page 0. */
static void page_rest(uint8_t *cert, uint16_t total, uint16_t got)
{
    for (uint8_t page = 1u; got < total; page++) {
        tfw_reader_t r;

        tfw_reader_init(&r, &page, 1u);
        TEST_ASSERT_EQUAL_UINT16(total, cert_page(&r, cert, &got));
    }
}

/* ATTEST_CERT for the nonce, every page. The certificate's length. */
static uint16_t mint(const uint8_t *nonce, uint8_t *cert)
{
    uint16_t got   = 0u;
    uint16_t total = mint_first(nonce, cert, &got);

    page_rest(cert, total, got);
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
    TEST_ASSERT_EQUAL_UINT16(UCCS_LEN, TFW_UCCS_V3_LEN(HAS_APP, HAS_HSM, TFWV_UCCS_V3_SWVER_LEN));
    TEST_ASSERT_EQUAL_INT(4 + (int)TFW_ALIAS_TBS_LEN - (int)UCCS_LEN, at);
    /* The one-layer set never carries the application's hash. */
    TEST_ASSERT_EQUAL(HAS_APP, find(got, n, APPHASH, TFW_SHA256_LEN) >= 0);
}

/* The two heads the layer set decides: with "app" or the security-event
 * record the extensions [3] and the SEQUENCE OF pass 255 bytes and are 0x82
 * heads; under "fw" alone both stay 0x81. The TBS is 0x82 under every set. */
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
    if (EXTS_82) {
        tag = (uint16_t)(((uint16_t)got[CERT_OFF_EXTS + 2u] << 8) | got[CERT_OFF_EXTS + 3u]);
        seq = (uint16_t)(((uint16_t)got[CERT_OFF_EXTS + 6u] << 8) | got[CERT_OFF_EXTS + 7u]);
        TEST_ASSERT_EQUAL_HEX8(0x82u, got[CERT_OFF_EXTS + 1u]);
        TEST_ASSERT_EQUAL_HEX8(0x30u, got[CERT_OFF_EXTS + 4u]);
        TEST_ASSERT_EQUAL_HEX8(0x82u, got[CERT_OFF_EXTS + 5u]);
        TEST_ASSERT_EQUAL_UINT16(PICK(0u, 0x0112u, 0x0110u, 0x0141u), tag);
        TEST_ASSERT_EQUAL_UINT16(PICK(0u, 0x010Eu, 0x010Cu, 0x013Du), seq);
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
    TEST_ASSERT_EQUAL_HEX8(EXTS_82 ? 0x82u : 0x81u, got[CERT_OFF_EXTS + 1u]);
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

/* Where the document carries this digest as its a6 submodule,
 * 19 01 0A A1 62 61 36 <digest>, or -1. */
static int find_a6(const uint8_t *doc, uint16_t n, const uint8_t dsd[TFW_HSM_DSD_LEN])
{
    uint8_t x[7u + TFW_HSM_DSD_LEN] = { 0x19, 0x01, 0x0A, 0xA1, 0x62, 0x61, 0x36 };

    memcpy(&x[7], dsd, TFW_HSM_DSD_LEN);
    return find(doc, n, x, sizeof x);
}

static void move_the_record(uint8_t what)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(1u, what, TFW_OK, 7u));
}

/* Each mint carries the digest of the record as it stands: the erased one's,
 * then, once an event is recorded, the new one and not the old. */
static void test_the_mint_carries_the_records_digest(void)
{
    static uint8_t cert[DOC_MAX];
    uint8_t        erased[TFW_HSM_DSD_LEN], moved[TFW_HSM_DSD_LEN];
    uint16_t       n;

    provision();
    app_on = 1u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(erased));
    n = mint(NONCE, cert);
    TEST_ASSERT_TRUE(find_a6(cert, n, erased) >= 0);

    move_the_record(1u);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(moved));
    TEST_ASSERT_TRUE(memcmp(erased, moved, sizeof erased) != 0);
    n = mint(NONCE, cert);
    TEST_ASSERT_TRUE(find_a6(cert, n, moved) >= 0);
    TEST_ASSERT_EQUAL_INT(-1, find_a6(cert, n, erased));
}

/* One certificate reads the record once, at the mint: the pages after it and
 * ATTEST_CSR carry the digest it took, though the record moved between them. */
static void test_the_records_digest_is_taken_once_per_mint(void)
{
    static uint8_t    cert[DOC_MAX];
    uint8_t           cri[DOC_MAX];
    uint8_t           taken[TFW_HSM_DSD_LEN];
    uint8_t           fw[TFW_SHA256_LEN], digest[TFW_SHA256_LEN];
    uint8_t           out[TFW_MAX_PAYLOAD];
    uint16_t          got = 0u, once, total;
    tfw_reader_t      r;
    tfw_writer_t      w;
    tfw_alias_parts_t p;

    provision();
    app_on       = 1u;
    g_head_reads = 0u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(taken));
    once = g_head_reads;
    TEST_ASSERT_TRUE(once > 0u);

    g_head_reads = 0u;
    total = mint_first(NONCE, cert, &got);
    TEST_ASSERT_TRUE(got < total);
    TEST_ASSERT_EQUAL_UINT16(once, g_head_reads);

    move_the_record(2u);
    g_head_reads = 0u;
    page_rest(cert, total, got);
    tfw_reader_init(&r, NONCE, TFW_ALIAS_NONCE_LEN);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cmd(&r, &w));
    TEST_ASSERT_EQUAL_UINT16(0u, g_head_reads);
    TEST_ASSERT_TRUE(find_a6(cert, total, taken) >= 0);

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_measurement_for(NONCE, fw));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_layers_for(NONCE, &p));
    p.nonce   = NONCE;
    p.ueid    = tfw_attest_device_id();
    p.fw_hash = fw;
    p.pubkey  = tfw_model_deviceid_public();
    p.sig     = NULL;
    p.tier    = TFW_CRYPTO_SECURE_ELEMENT;
    TEST_ASSERT_TRUE(find_a6(cri, collect_cri(&p, cri), taken) >= 0);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri_digest(&p, digest));
    TEST_ASSERT_TRUE(tfw_model_p256_verify(p.pubkey, digest, out));
}

/* A record that cannot be read refuses the mint with the store's status. */
static void test_an_unreadable_record_refuses_the_mint(void)
{
    uint8_t      out[TFW_MAX_PAYLOAD];
    tfw_reader_t r;
    tfw_writer_t w;

    provision();
    app_on        = 1u;
    g_head_get_st = TFW_ERR_NO_STORE;
    tfw_reader_init(&r, NONCE, TFW_ALIAS_NONCE_LEN);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_ERR_NO_STORE, tfw_alias_cmd(&r, &w));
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
    if (HAS_HSM) {
        RUN_TEST(test_the_mint_carries_the_records_digest);
        RUN_TEST(test_the_records_digest_is_taken_once_per_mint);
        RUN_TEST(test_an_unreadable_record_refuses_the_mint);
    }
    return UNITY_END();
}
