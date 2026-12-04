/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * ATTEST_CSR over the version-2 claims set (#283, docs/plans/283.md slice 2).
 * The CertificationRequestInfo is pinned to TFWV_CSR_V2_CRI; the command takes
 * no digest of its own: it signs the claims set the certificate for that nonce
 * carried, so an entry appended after the mint does not reach the request.
 * Requirement 4 of docs/xkms-adapter/engineering.md.
 */
#include <string.h>
#include "unity.h"
#include "csr.h"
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
#include "handoff.h"
#include "platform_id.h"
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

/* The record's store, in RAM (as in test_hsm_digest.c). */
static tfw_hsm_store_head_t g_head;
static tfw_hsm_entry_t      g_slot[TFW_HSM_RECORD_MAX];

tfw_status_t tfw_hsm_store_head_get(tfw_hsm_store_head_t *out)
{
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

static const uint8_t NONCE[]  = TFWV_UCCS_NONCE;
static const uint8_t UEID[]   = TFWV_UCCS_UEID;
static const uint8_t FWHASH[] = TFWV_UCCS_FWHASH;
static const uint8_t PUBKEY[] = TFWV_ALIAS_PUBKEY;
static const uint8_t UCCS[]   = TFWV_UCCS_V2;
static const uint8_t CRI[]    = TFWV_CSR_V2_CRI;
static const uint8_t CRIDIG[] = TFWV_CSR_V2_CRI_DIGEST;

#define DOC_MAX 768u

void setUp(void)
{
    tfw_model_reset();
    tfw_attest_reset_state();
    tfw_alias_reset_state();
    memset(test_eeprom, 0, sizeof test_eeprom);
    memset(test_handoff, 0, sizeof test_handoff);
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
    p.sig     = NULL;
    p.tier    = TFW_CRYPTO_SECURE_ELEMENT;
    return p;
}

static uint16_t collect(const tfw_alias_parts_t *p, uint8_t *dst)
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

static void test_the_v2_request_info_is_the_bytes_the_vector_pins(void)
{
    tfw_alias_parts_t p = pinned();
    uint8_t          got[DOC_MAX];
    uint8_t          d[TFW_SHA256_LEN];

    /* The empty record's digest, as the vector was built over. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
    TEST_ASSERT_EQUAL_UINT16(TFWV_CSR_V2_CRI_LEN, TFW_CSR_CRI_LEN);
    TEST_ASSERT_EQUAL_UINT16(TFWV_CSR_V2_CRI_LEN, collect(&p, got));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(CRI, got, TFWV_CSR_V2_CRI_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri_digest(&p, d));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(CRIDIG, d, TFW_SHA256_LEN);
    /* The claims set inside is the version-2 vector, byte for byte. */
    TEST_ASSERT_TRUE(carries(got, TFWV_CSR_V2_CRI_LEN, UCCS, TFWV_UCCS_V2_LEN));
}

static void test_the_csr_carries_the_claims_the_certificate_carried(void)
{
    static uint8_t   cert[DOC_MAX];
    uint8_t          minted[TFW_HSM_DSD_LEN], moved[TFW_HSM_DSD_LEN];
    uint8_t          fw[TFW_SHA256_LEN];
    uint8_t          out[TFW_MAX_PAYLOAD];
    uint8_t          digest[TFW_SHA256_LEN];
    uint8_t          len;
    uint16_t         n;
    tfw_reader_t     r;
    tfw_writer_t     w;
    tfw_alias_parts_t p;

    provision();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(minted));
    n = mint(NONCE, cert);
    TEST_ASSERT_TRUE(carries(cert, n, minted, TFW_HSM_DSD_LEN));

    /* The engine appends after the mint. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(1u, 3u, TFW_OK, 9u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(moved));
    TEST_ASSERT_FALSE(memcmp(minted, moved, TFW_HSM_DSD_LEN) == 0);

    tfw_reader_init(&r, NONCE, TFW_ALIAS_NONCE_LEN);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cmd(&r, &w));
    len = tfw_writer_len(&w);
    TEST_ASSERT_EQUAL_UINT8(TFW_SIG_LEN, len);

    /* The request verifies over the claims set the mint kept... */
    tfw_attest_measurement(fw);
    p.nonce   = NONCE;
    p.ueid    = tfw_attest_device_id();
    p.fw_hash = fw;
    p.pubkey  = tfw_model_deviceid_public();
    p.sig     = NULL;
    p.tier    = TFW_CRYPTO_SECURE_ELEMENT;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri_digest(&p, digest));
    TEST_ASSERT_TRUE(tfw_model_p256_verify(p.pubkey, digest, out));

    /* ...and not over one carrying the record as it is now. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri_digest(&p, digest));
    TEST_ASSERT_FALSE(tfw_model_p256_verify(p.pubkey, digest, out));
}

/* The PermanentIdentifier spells, in lowercase hex, the bytes the version
 * header names: TFW_ALIAS_CLAIMS_UEID_LEN of them at TFW_ALIAS_CLAIMS_OFF_UEID
 * in the claims set this version encodes, and spells them once, straight
 * after its 0C 22 header. */
static void test_the_ueid_hex_is_the_claims_bytes_at_the_header_offset(void)
{
    static const char digits[] = "0123456789abcdef";
    tfw_alias_parts_t p = pinned();
    uint8_t          claims[TFW_ALIAS_CLAIMS_LEN];
    uint8_t          want[2u * TFW_ALIAS_CLAIMS_UEID_LEN];
    uint8_t          got[DOC_MAX];
    uint16_t         n, i, at = 0u, seen = 0u;
    tfw_writer_t     w;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_take());
    tfw_writer_init(&w, claims, (uint8_t)TFW_ALIAS_CLAIMS_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tmpl_claims(&w, &p));
    TEST_ASSERT_EQUAL_UINT16(TFW_ALIAS_CLAIMS_LEN, tfw_writer_len(&w));
    /* The bytes there are the UEID: type 01, then the device id. */
    TEST_ASSERT_EQUAL_UINT16(1u + TFW_ATTEST_ID_LEN, TFW_ALIAS_CLAIMS_UEID_LEN);
    TEST_ASSERT_EQUAL_HEX8(0x01u, claims[TFW_ALIAS_CLAIMS_OFF_UEID]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UEID, &claims[TFW_ALIAS_CLAIMS_OFF_UEID + 1u],
                                 TFW_ATTEST_ID_LEN);
    for (i = 0u; i < TFW_ALIAS_CLAIMS_UEID_LEN; i++) {
        want[2u * i]      = (uint8_t)digits[claims[TFW_ALIAS_CLAIMS_OFF_UEID + i] >> 4];
        want[2u * i + 1u] = (uint8_t)digits[claims[TFW_ALIAS_CLAIMS_OFF_UEID + i] & 0x0Fu];
    }

    n = collect(&p, got);
    for (i = 2u; (uint16_t)(i + sizeof want) <= n; i++) {
        if (memcmp(&got[i], want, sizeof want) == 0) {
            at = i;
            seen++;
        }
    }
    TEST_ASSERT_EQUAL_UINT16(1u, seen);
    TEST_ASSERT_EQUAL_HEX8(0x0Cu, got[at - 2u]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)sizeof want, got[at - 1u]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_v2_request_info_is_the_bytes_the_vector_pins);
    RUN_TEST(test_the_csr_carries_the_claims_the_certificate_carried);
    RUN_TEST(test_the_ueid_hex_is_the_claims_bytes_at_the_header_offset);
    return UNITY_END();
}
