/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The version-2 alias certificate (#283, docs/plans/283.md slice 2): an image
 * that keeps the security-event record links alias_tmpl_v2.c, whose claims
 * set carries the record's Detached Submodule Digest. The bytes are pinned to
 * TFWV_ALIAS_V2_CERT; the command path proves the digest is taken once per
 * mint, never on a page read, and that an unreadable record refuses the mint.
 *
 * The record's store is this file's own (as in test_hsm_digest.c), so a test
 * can make its head unreadable. Requirement 4 of
 * docs/xkms-adapter/engineering.md, "device-security-event-evidence".
 */
#include <string.h>
#include "unity.h"
#include "alias.h"
#include "alias_tmpl.h"
#include "attest.h"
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
#include "boot_platform.h"
#include "handoff.h"
#include "platform_id.h"
#include "sha256.h"
#include "hsm_digest.h"
#include "hsm_record.h"
#include "hsm_store.h"

tfw_ms_t tfw_hal_millis(void) { return 0u; }

/* No application runs here: the claims set carries the firmware measurement. */
tfw_status_t tfw_app_runner_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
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

/* The record's store, in RAM, with a head that can be made unreadable. */
static tfw_hsm_store_head_t g_head;
static tfw_hsm_entry_t      g_slot[TFW_HSM_RECORD_MAX];
static tfw_status_t         g_head_get_st;
/* Entry reads that succeed before tfw_hsm_store_get fails; -1 never fails. */
static int                  g_get_ok_left;

tfw_status_t tfw_hsm_store_head_get(tfw_hsm_store_head_t *out)
{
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
    if (g_get_ok_left == 0) {
        return TFW_ERR_NO_STORE;
    }
    if (g_get_ok_left > 0) {
        g_get_ok_left--;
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

static const uint8_t NONCE[]  = TFWV_UCCS_NONCE;
static const uint8_t UEID[]   = TFWV_UCCS_UEID;
static const uint8_t FWHASH[] = TFWV_UCCS_FWHASH;
static const uint8_t PUBKEY[] = TFWV_ALIAS_PUBKEY;
static const uint8_t SIG[]    = TFWV_ALIAS_CERT_SIG;
static const uint8_t CERT[]   = TFWV_ALIAS_V2_CERT;
static const uint8_t TBSDIG[] = TFWV_ALIAS_V2_TBS_DIGEST;

#define CERT_MAX 768u

void setUp(void)
{
    tfw_model_reset();
    tfw_attest_reset_state();
    tfw_alias_reset_state();
    memset(test_eeprom, 0, sizeof test_eeprom);
    memset(test_handoff, 0, sizeof test_handoff);
    g_head_get_st = TFW_OK;
    g_get_ok_left = -1;
    (void)tfw_hsm_store_erase();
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
    p.nonce   = NONCE;
    p.ueid    = UEID;
    p.fw_hash = FWHASH;
    p.pubkey  = PUBKEY;
    p.sig     = SIG;
    p.tier    = TFW_CRYPTO_SECURE_ELEMENT;
    return p;
}

static uint16_t collect(const tfw_alias_parts_t *p, uint8_t *dst)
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

/* One TLV, minimal-length DER, its constructed contents exactly filled. Its
 * length, or 0 when anything does not describe the bytes that follow. */
static uint16_t der_tlv(const uint8_t *p, uint16_t n, uint8_t depth)
{
    uint16_t hdr = 2u;
    uint16_t len;

    if (depth > 8u || n < 2u) {
        return 0u;
    }
    if ((p[0] & 0x1Fu) == 0x1Fu) {
        return 0u;
    }
    if (p[1] < 0x80u) {
        len = p[1];
    } else if (p[1] == 0x81u) {
        if (n < 3u || p[2] < 0x80u) {
            return 0u;
        }
        len = p[2];
        hdr = 3u;
    } else if (p[1] == 0x82u) {
        if (n < 4u || p[2] == 0u) {
            return 0u;
        }
        len = (uint16_t)(((uint16_t)p[2] << 8) | p[3]);
        hdr = 4u;
    } else {
        return 0u;
    }
    if ((uint32_t)hdr + (uint32_t)len > (uint32_t)n) {
        return 0u;
    }
    if (p[0] & 0x20u) {
        uint16_t off = 0u;
        while (off < len) {
            uint16_t k = der_tlv(&p[hdr + off], (uint16_t)(len - off),
                                 (uint8_t)(depth + 1u));
            if (k == 0u) {
                return 0u;
            }
            off = (uint16_t)(off + k);
        }
    }
    return (uint16_t)(hdr + len);
}

static uint8_t der_exact(const uint8_t *p, uint16_t n)
{
    return (uint8_t)(der_tlv(p, n, 0u) == n);
}

/* Whether the document carries these bytes anywhere. */
static uint8_t carries(const uint8_t *doc, uint16_t n, const uint8_t *x, uint16_t xn)
{
    uint16_t i;

    for (i = 0u; (uint16_t)(i + xn) <= n; i++) {
        if (memcmp(&doc[i], x, xn) == 0) {
            return 1u;
        }
    }
    return 0u;
}

/* ATTEST_CERT with NONCE: the mint and its first page. The total length. */
static uint16_t mint_first(uint8_t *doc, uint16_t *got)
{
    uint8_t      out[TFW_MAX_PAYLOAD];
    uint8_t      len;
    tfw_reader_t r;
    tfw_writer_t w;

    tfw_reader_init(&r, NONCE, TFW_ALIAS_NONCE_LEN);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cmd(&r, &w));
    len  = tfw_writer_len(&w);
    memcpy(doc, &out[3], (size_t)(len - 3u));
    *got = (uint16_t)(len - 3u);
    return (uint16_t)((uint16_t)out[1] | ((uint16_t)out[2] << 8));
}

/* The remaining pages of the certificate the last mint kept. */
static void page_rest(uint8_t *doc, uint16_t total, uint16_t got)
{
    uint8_t      out[TFW_MAX_PAYLOAD];
    uint8_t      len, page;
    tfw_reader_t r;
    tfw_writer_t w;

    for (page = 1u; got < total; page++) {
        tfw_reader_init(&r, &page, 1u);
        tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cmd(&r, &w));
        len = tfw_writer_len(&w);
        memcpy(&doc[got], &out[3], (size_t)(len - 3u));
        got = (uint16_t)(got + (len - 3u));
    }
    TEST_ASSERT_EQUAL_UINT16(total, got);
}

static uint16_t mint_and_page(uint8_t *doc)
{
    uint16_t got   = 0u;
    uint16_t total = mint_first(doc, &got);

    page_rest(doc, total, got);
    return total;
}

static void append_entry(uint8_t what)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(1u, what, TFW_OK, 7u));
}

static void current_dsd(uint8_t dsd[TFW_HSM_DSD_LEN])
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(dsd));
}

static void test_the_v2_certificate_is_the_bytes_the_vector_pins(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          got[CERT_MAX];
    uint8_t          d[TFW_SHA256_LEN];

    /* The empty record's digest, as the vector was built over. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
    TEST_ASSERT_EQUAL_UINT16(TFWV_ALIAS_V2_CERT_LEN, collect(&p, got));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(CERT, got, TFWV_ALIAS_V2_CERT_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, d));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(TBSDIG, d, TFW_SHA256_LEN);
}

static void test_the_v2_tbs_lengths_describe_the_document(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          got[CERT_MAX];
    uint16_t         n;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
    n = collect(&p, got);
    /* Every DER length, the 82 forms version 2 moved to among them, read back
     * against the bytes that follow it, the certificate's outer one first. */
    TEST_ASSERT_TRUE(der_exact(got, n));
    /* The TBS itself, and the evidence Extension at the offset the header
     * exports, whose contents are the claims set. */
    TEST_ASSERT_TRUE(der_tlv(&got[4], (uint16_t)(n - 4u), 0u) > TFW_ALIAS_TBS_PREFIX_LEN);
    TEST_ASSERT_TRUE(der_exact(&got[4u + TFW_ALIAS_TBS_OFF_UCCS_EXT],
                               (uint16_t)(TFW_ALIAS_TBS_UCCS_EXT_LEN + TFW_ALIAS_CLAIMS_LEN)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&CERT[4u + TFW_ALIAS_TBS_OFF_UCCS_EXT + TFW_ALIAS_TBS_UCCS_EXT_LEN],
                                 &got[4u + TFW_ALIAS_TBS_OFF_UCCS_EXT + TFW_ALIAS_TBS_UCCS_EXT_LEN],
                                 TFW_ALIAS_CLAIMS_LEN);
    TEST_ASSERT_EQUAL_UINT16(TFWV_UCCS_V2_LEN, TFW_ALIAS_CLAIMS_LEN);
}

static void test_each_mint_takes_the_digest_afresh(void)
{
    uint8_t  doc[CERT_MAX];
    uint8_t  before[TFW_HSM_DSD_LEN], after[TFW_HSM_DSD_LEN];
    uint16_t n;

    provision();
    current_dsd(before);
    n = mint_and_page(doc);
    TEST_ASSERT_TRUE(der_exact(doc, n));
    TEST_ASSERT_TRUE(carries(doc, n, before, TFW_HSM_DSD_LEN));

    append_entry(1u);
    current_dsd(after);
    TEST_ASSERT_FALSE(memcmp(before, after, TFW_HSM_DSD_LEN) == 0);
    n = mint_and_page(doc);
    TEST_ASSERT_TRUE(carries(doc, n, after, TFW_HSM_DSD_LEN));
    TEST_ASSERT_FALSE(carries(doc, n, before, TFW_HSM_DSD_LEN));
}

static void test_a_page_read_does_not_retake_the_digest(void)
{
    uint8_t  doc[CERT_MAX];
    uint8_t  minted[TFW_HSM_DSD_LEN], moved[TFW_HSM_DSD_LEN];
    uint16_t got = 0u, total;

    provision();
    current_dsd(minted);
    total = mint_first(doc, &got);
    TEST_ASSERT_TRUE(got < total);
    append_entry(2u);
    current_dsd(moved);
    page_rest(doc, total, got);
    TEST_ASSERT_TRUE(der_exact(doc, total));
    TEST_ASSERT_TRUE(carries(doc, total, minted, TFW_HSM_DSD_LEN));
    TEST_ASSERT_FALSE(carries(doc, total, moved, TFW_HSM_DSD_LEN));
}

static void test_an_unreadable_record_refuses_the_mint_and_leaves_no_certificate(void)
{
    uint8_t      doc[CERT_MAX];
    uint8_t      out[TFW_MAX_PAYLOAD];
    uint8_t      page = 1u;
    tfw_reader_t r;
    tfw_writer_t w;

    provision();
    (void)mint_and_page(doc);   /* a certificate the refusal must not leave */
    g_head_get_st = TFW_ERR_NO_STORE;
    tfw_reader_init(&r, NONCE, TFW_ALIAS_NONCE_LEN);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_ERR_NO_STORE, tfw_alias_cmd(&r, &w));

    g_head_get_st = TFW_OK;
    tfw_reader_init(&r, &page, 1u);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_alias_cmd(&r, &w));
}

/* Review round 1 (low 1): a take the record refuses partway, after its first
 * pass read every entry and its second pass failed on one, leaves the digest
 * the claims set encodes exactly as the last good take left it. */
static void test_a_take_refused_partway_keeps_the_last_taken_digest(void)
{
    uint8_t      kept[TFW_HSM_DSD_LEN], moved[TFW_HSM_DSD_LEN];
    uint8_t      fw[TFW_SHA256_LEN];
    uint8_t      claims[TFW_ALIAS_CLAIMS_LEN];
    tfw_writer_t w;
    tfw_alias_parts_t p;

    provision();
    append_entry(1u);
    current_dsd(kept);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());

    append_entry(2u);
    current_dsd(moved);
    TEST_ASSERT_FALSE(memcmp(kept, moved, TFW_HSM_DSD_LEN) == 0);
    /* Count one good take's entry reads (two passes), then let the first
     * pass through whole and fail the second on its first entry. */
    g_get_ok_left = 1000;
    current_dsd(moved);
    TEST_ASSERT_TRUE((1000 - g_get_ok_left) >= 2);
    g_get_ok_left = (1000 - g_get_ok_left) / 2;
    TEST_ASSERT_EQUAL(TFW_ERR_NO_STORE, tfw_alias_tmpl_take());
    TEST_ASSERT_EQUAL(0, g_get_ok_left);   /* it failed partway, not at once */
    g_get_ok_left = -1;

    memset(fw, 0x5A, sizeof fw);
    memset(&p, 0, sizeof p);
    p.nonce   = NONCE;
    p.ueid    = UEID;
    p.fw_hash = fw;
    tfw_writer_init(&w, claims, sizeof claims);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_claims(&w, &p));
    TEST_ASSERT_EQUAL_UINT16(TFW_ALIAS_CLAIMS_LEN, tfw_writer_len(&w));
    TEST_ASSERT_TRUE(carries(claims, TFW_ALIAS_CLAIMS_LEN, kept, TFW_HSM_DSD_LEN));
    TEST_ASSERT_FALSE(carries(claims, TFW_ALIAS_CLAIMS_LEN, moved, TFW_HSM_DSD_LEN));
}

/* The bounds tmpl.h states for version 2: a certificate is its TBS plus 27
 * bytes when both signature INTEGERs are one byte, and the software-rooted
 * TBS plus 91 -- 612, the largest document either version signs -- when both
 * need a 0x00 pad. */
static void test_the_v2_certificate_spans_the_bounds_tmpl_h_states(void)
{
    static uint8_t   got[CERT_MAX];
    uint8_t          sig[TFW_SIG_LEN];
    tfw_alias_parts_t p = pinned();

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
    TEST_ASSERT_EQUAL_UINT16(520u, TFW_ALIAS_TBS_LEN);

    memset(sig, 0x00, sizeof sig);
    sig[31] = 0x01u;
    sig[63] = 0x01u;
    p.sig = sig;
    TEST_ASSERT_EQUAL_UINT16(520u + 27u, collect(&p, got));
    TEST_ASSERT_TRUE(der_exact(got, 547u));

    memset(sig, 0xFF, sizeof sig);
    p.tier = TFW_CRYPTO_SOFTWARE;
    TEST_ASSERT_EQUAL_UINT16(521u + 91u, collect(&p, got));
    TEST_ASSERT_TRUE(der_exact(got, 612u));
}

/* DiceTcbInfo vendorInfo [8], after flags [7]: the bytes RootTypeVendorInfo
 * returns (go-xkms v0.65.0-alpha, pkg/attestation/dice/roottype.go), the OID
 * 1.3.6.1.4.1.29377.101.24.1 for a hardware root, .24.2 for the soft root. */
static const uint8_t TCB_HARDWARE[] = {
    0x30, 0x1E, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x14,
    0x30, 0x12, 0x87, 0x01, 0x00,
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x01
};
static const uint8_t TCB_SOFTWARE[] = {
    0x30, 0x1F, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x15,
    0x30, 0x13, 0x87, 0x02, 0x06, 0x40,
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x02
};

/* Each tier's v2 certificate carries its root type; only the soft root is
 * software, and its TBS is the one byte longer the flags make it. */
static void test_each_v2_tier_carries_its_root_type(void)
{
    static uint8_t       got[CERT_MAX];
    static const tfw_crypto_tier_t hw[] = { TFW_CRYPTO_SECURE_ELEMENT,
                                            TFW_CRYPTO_TPM2 };
    tfw_alias_parts_t    p = pinned();
    uint8_t              d[TFW_SHA256_LEN], want[TFW_SHA256_LEN];
    uint16_t             n;
    size_t               i;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
    for (i = 0u; i < sizeof hw / sizeof hw[0]; i++) {
        p.tier = hw[i];
        n = collect(&p, got);
        TEST_ASSERT_TRUE(der_exact(got, n));
        TEST_ASSERT_TRUE(carries(got, n, TCB_HARDWARE, sizeof TCB_HARDWARE));
        TEST_ASSERT_FALSE(carries(got, n, TCB_SOFTWARE, sizeof TCB_SOFTWARE));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, d));
        tfw_sha256(&got[4], 520u, want);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(want, d, TFW_SHA256_LEN);
    }

    p.tier = TFW_CRYPTO_SOFTWARE;
    n = collect(&p, got);
    TEST_ASSERT_TRUE(der_exact(got, n));
    TEST_ASSERT_TRUE(carries(got, n, TCB_SOFTWARE, sizeof TCB_SOFTWARE));
    TEST_ASSERT_FALSE(carries(got, n, TCB_HARDWARE, sizeof TCB_HARDWARE));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, d));
    tfw_sha256(&got[4], 521u, want);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, d, TFW_SHA256_LEN);
}

/* The header length of the minimal-DER TLV at p: 2, 3 or 4. */
static uint16_t der_hdr(const uint8_t *p)
{
    return (uint16_t)(p[1] < 0x80u ? 2u : (p[1] == 0x81u ? 3u : 4u));
}

/* One INTEGER of an ECDSA-Sig-Value, a minimal positive DER integer, written
 * right-aligned into 32 bytes. The offset past it. */
static uint16_t sig_int(const uint8_t *p, uint8_t out[32])
{
    uint16_t n = p[1];
    const uint8_t *v = &p[2];

    TEST_ASSERT_EQUAL_HEX8(0x02u, p[0]);
    TEST_ASSERT_TRUE(n >= 1u && n <= 33u);
    if (n == 33u) {
        TEST_ASSERT_EQUAL_HEX8(0x00u, v[0]);
        v++;
        n--;
    }
    memset(out, 0, 32u);
    memcpy(&out[32u - n], v, n);
    return (uint16_t)(2u + p[1]);
}

/* Review round 28 (L1): the signature in the certificate the device paged out
 * verifies, under the element's DeviceID public key, over SHA-256 of the TBS
 * bytes as paged -- not over a digest rebuilt from the parts -- so a step
 * table that hashed other bytes than it pages out fails here. */
static void test_the_v2_signature_is_over_the_tbs_the_device_paged_out(void)
{
    uint8_t  doc[CERT_MAX];
    uint8_t  digest[TFW_SHA256_LEN];
    uint8_t  sig[TFW_SIG_LEN];
    const uint8_t *pub;
    uint16_t n, off, tbs_len, alg_len, bits_len;

    provision();
    pub = tfw_model_deviceid_public();
    TEST_ASSERT_NOT_NULL(pub);
    n = mint_and_page(doc);
    TEST_ASSERT_TRUE(der_exact(doc, n));

    /* Certificate ::= SEQUENCE { tbs, signatureAlgorithm, signatureValue } */
    TEST_ASSERT_EQUAL_HEX8(0x30u, doc[0]);
    off = der_hdr(doc);
    TEST_ASSERT_EQUAL_HEX8(0x30u, doc[off]);
    tbs_len = der_tlv(&doc[off], (uint16_t)(n - off), 0u);
    TEST_ASSERT_TRUE(tbs_len > TFW_ALIAS_TBS_PREFIX_LEN);
    tfw_sha256(&doc[off], tbs_len, digest);
    off = (uint16_t)(off + tbs_len);

    TEST_ASSERT_EQUAL_HEX8(0x30u, doc[off]);
    alg_len = der_tlv(&doc[off], (uint16_t)(n - off), 0u);
    TEST_ASSERT_TRUE(alg_len > 0u);
    off = (uint16_t)(off + alg_len);

    /* BIT STRING, no unused bits, wrapping SEQUENCE { INTEGER r, INTEGER s } */
    TEST_ASSERT_EQUAL_HEX8(0x03u, doc[off]);
    bits_len = der_tlv(&doc[off], (uint16_t)(n - off), 0u);
    TEST_ASSERT_EQUAL_UINT16(n, (uint16_t)(off + bits_len));
    off = (uint16_t)(off + der_hdr(&doc[off]));
    TEST_ASSERT_EQUAL_HEX8(0x00u, doc[off]);
    off++;
    TEST_ASSERT_EQUAL_HEX8(0x30u, doc[off]);
    off = (uint16_t)(off + der_hdr(&doc[off]));
    off = (uint16_t)(off + sig_int(&doc[off], &sig[0]));
    off = (uint16_t)(off + sig_int(&doc[off], &sig[32]));
    TEST_ASSERT_EQUAL_UINT16(n, off);

    TEST_ASSERT_TRUE(tfw_model_p256_verify(pub, digest, sig));

    /* And the same signature does not verify over any other TBS. */
    digest[0] ^= 0x01u;
    TEST_ASSERT_FALSE(tfw_model_p256_verify(pub, digest, sig));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_v2_certificate_is_the_bytes_the_vector_pins);
    RUN_TEST(test_the_v2_tbs_lengths_describe_the_document);
    RUN_TEST(test_each_mint_takes_the_digest_afresh);
    RUN_TEST(test_a_page_read_does_not_retake_the_digest);
    RUN_TEST(test_an_unreadable_record_refuses_the_mint_and_leaves_no_certificate);
    RUN_TEST(test_a_take_refused_partway_keeps_the_last_taken_digest);
    RUN_TEST(test_the_v2_certificate_spans_the_bounds_tmpl_h_states);
    RUN_TEST(test_each_v2_tier_carries_its_root_type);
    RUN_TEST(test_the_v2_signature_is_over_the_tbs_the_device_paged_out);
    return UNITY_END();
}
