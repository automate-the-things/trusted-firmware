/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32-P4's alias certificate (#48, SPEC row esp32-p4, device-attest-01).
 *
 * ATTEST_CERT and ATTEST_CSR through src/caps/alias.c and src/caps/csr.c over
 * the real src/hal/esp32/crypto_hmac_p256.c: the subject key is the DeviceID
 * the HMAC peripheral derives from the UDS in an HMAC_UP eFuse block, the
 * certificate and the request are signed with it, and the tier is the
 * element's, so the DiceTcbInfo flags stay clear. With no UDS burned there is
 * no key to certify and the command answers NOT_PROVISIONED.
 *
 * The part's stand-ins (eFuse purpose lookup, HMAC, RNG, log) are
 * test_esp_crypto_hmac_p256.c's; the paging and DER walk test_alias.c's.
 */

#include <stdarg.h>
#include <string.h>
#include "unity.h"
#include "uECC.h"
#include "esp_efuse.h"
#include "esp_hmac.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "esp_private/adc_share_hw_ctrl.h"
#include "tfw/app.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/protocol.h"
#include "tfw/boot.h"
#include "tfw/hal.h"
#include "../../src/caps/alias.h"
#include "../../src/caps/attest.h"
#include "../../src/caps/csr.h"
#include "../../src/core/handoff.h"
#include "../../src/core/platform_id.h"
#include "../../boot/boot_measure.h"
#include "../../src/crypto/sha256.h"

#define CERT_MAX 512u

/* test_deviceid_p256.c's SEED_PUB: the P-256 point of HMAC(0x00..0x1f,
 * "tfw-deviceid-v1"), from an independent derivation. */
static const uint8_t UDS_PUB[64] = {
    0xC4,0x57,0x5D,0x64,0xA4,0xD8,0x9A,0x2A,0x53,0x2B,0x03,0x82,0xF3,0xA0,0x02,0xA2,
    0xB7,0x8D,0x4E,0xCB,0xC1,0x70,0x50,0x7E,0xDE,0x97,0x91,0xEB,0xFC,0xC9,0x7F,0x0E,
    0x55,0x4D,0xFC,0xFD,0x69,0x4E,0x65,0x91,0x04,0xB0,0xDE,0xEE,0xAC,0xCE,0x0C,0x47,
    0x00,0x2A,0x51,0x6E,0xA8,0xE5,0xF0,0xCE,0x96,0x22,0x0E,0x84,0x1C,0xC7,0x5C,0xA6
};

/* test_alias.c's EXT_ELEMENT past its [3] header: the DiceTcbInfo extension
 * whose flags are 87 01 00, all clear, and whose vendorInfo is the hardware
 * root type (#48). */
static const uint8_t TCB_CLEAR[] = {
    0x30, 0x1E, 0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x01, 0x04, 0x14,
    0x30, 0x12, 0x87, 0x01, 0x00,
    0x88, 0x0D, 0x06, 0x0B, 0x2B, 0x06, 0x01, 0x04, 0x01, 0x81, 0xE5, 0x41,
    0x65, 0x18, 0x01
};
/* The flags a software root sets (notSecure), which this tier never does. */
static const uint8_t FLAGS_NOT_SECURE[] = { 0x87, 0x02, 0x06, 0x40 };

/* ---- the part: one HMAC_UP key block, or none ---------------------------- */

static uint8_t           uds[32];
static int               uds_burned;
static esp_efuse_block_t uds_block;
static uint8_t           test_handoff[TFW_BOOT_HANDOFF_LEN];
static uint8_t           test_nvm[TFW_BOOT_EE_LEN];
static uint8_t           test_eeprom[64];
static uint8_t           nonce[TFW_ALIAS_NONCE_LEN];

bool esp_efuse_find_purpose(esp_efuse_purpose_t purpose, esp_efuse_block_t *block)
{
    if (purpose != ESP_EFUSE_KEY_PURPOSE_HMAC_UP || !uds_burned) {
        return false;
    }
    *block = uds_block;
    return true;
}

/* The peripheral: a MAC under the key in the named block, which software never
 * reads. A key id that is not that block's has no HMAC_UP key behind it. */
esp_err_t esp_hmac_calculate(hmac_key_id_t key_id, const void *message,
                             size_t message_len, uint8_t *hmac)
{
    if (!uds_burned || (int)key_id != (int)uds_block - (int)EFUSE_BLK_KEY0) {
        return ESP_ERR_INVALID_ARG;
    }
    tfw_hmac_sha256(uds, (uint8_t)sizeof uds, (const uint8_t *)message,
                    (uint16_t)message_len, hmac);
    return ESP_OK;
}

esp_err_t adc_lock_try_acquire(adc_unit_t adc_unit) { (void)adc_unit; return ESP_OK; }
esp_err_t adc_lock_release(adc_unit_t adc_unit) { (void)adc_unit; return ESP_OK; }
void bootloader_random_enable(void) {}
void bootloader_random_disable(void) {}
void esp_fill_random(void *buf, size_t len) { memset(buf, 0xA5, len); }

void mock_esp_log(char level, const char *tag, const char *fmt, ...)
{
    (void)level; (void)tag; (void)fmt;
}

uint8_t *tfw_hal_handoff_block(void) { return test_handoff; }

tfw_status_t tfw_hal_nvm_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    if ((uint32_t)addr + len > sizeof test_nvm) {
        return TFW_ERR_CRC;
    }
    memcpy(buf, &test_nvm[addr], len);
    return TFW_OK;
}

tfw_status_t tfw_hal_eeprom_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    if ((uint32_t)addr + len > sizeof test_eeprom) { return TFW_ERR_RANGE; }
    memcpy(buf, &test_eeprom[addr], len);
    return TFW_OK;
}

tfw_ms_t tfw_hal_millis(void) { return 0u; }

/* No application runs: the firmware measurement is the claim. */
tfw_status_t tfw_app_runner_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

/* ---- helpers --------------------------------------------------------------- */

static void burn_uds(esp_efuse_block_t block)
{
    uint8_t i;

    for (i = 0u; i < 32u; i++) { uds[i] = i; }
    uds_burned = 1;
    uds_block  = block;
}

/* Layer 0's handoff for `tier` with a CDI of `cdi_byte`, then the provider's
 * init. */
static void boot_with(uint8_t tier, uint8_t cdi_byte)
{
    uint8_t cdi[32], measurement[32];

    memset(cdi, cdi_byte, sizeof cdi);
    memset(measurement, 0x3E, sizeof measurement);
    tfw_boot_handoff_build(test_handoff, tier, cdi, measurement, 1u, 0u);
    tfw_boot_handoff_init();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
}

static tfw_status_t run(const uint8_t *p, uint8_t n, uint8_t *out, uint8_t *len)
{
    static uint8_t in[TFW_MAX_PAYLOAD];
    tfw_reader_t    r;
    tfw_writer_t    w;
    tfw_status_t    st;

    memcpy(in, p, n);
    tfw_reader_init(&r, in, n);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    st = tfw_alias_cmd(&r, &w);
    *len = tfw_writer_len(&w);
    return st;
}

/* test_alias.c's: the length of one well-formed DER TLV at p, its constructed
 * contents walked, or 0. */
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

/* A burned UDS, a booted part, ATTEST_CERT on the 0xA5 nonce and every page
 * after it: the whole document, its length the total each page reports. */
static uint16_t mint_and_page(uint8_t *doc)
{
    uint8_t  out[TFW_MAX_PAYLOAD];
    uint8_t  len = 0u, page;
    uint16_t total, got;

    burn_uds(EFUSE_BLK_KEY1);
    boot_with((uint8_t)TFW_CRYPTO_SECURE_ELEMENT, 0x5A);
    TEST_ASSERT_EQUAL(TFW_OK, run(nonce, TFW_ALIAS_NONCE_LEN, out, &len));
    TEST_ASSERT_EQUAL_UINT8(0u, out[0]);
    total = (uint16_t)((uint16_t)out[1] | ((uint16_t)out[2] << 8));
    TEST_ASSERT_TRUE(total <= CERT_MAX);
    memcpy(doc, &out[3], (size_t)(len - 3u));
    got = (uint16_t)(len - 3u);
    for (page = 1u; got < total; page++) {
        TEST_ASSERT_EQUAL(TFW_OK, run(&page, 1u, out, &len));
        TEST_ASSERT_EQUAL_UINT8(page, out[0]);
        TEST_ASSERT_EQUAL_UINT16(total, (uint16_t)((uint16_t)out[1] | ((uint16_t)out[2] << 8)));
        memcpy(&doc[got], &out[3], (size_t)(len - 3u));
        got = (uint16_t)(got + (len - 3u));
    }
    TEST_ASSERT_EQUAL_UINT16(total, got);
    return total;
}

/* The offset of `needle` in `hay`, or -1. */
static int find(const uint8_t *hay, uint16_t n, const uint8_t *needle, uint16_t k)
{
    uint16_t i;

    for (i = 0u; (uint32_t)i + k <= n; i++) {
        if (memcmp(&hay[i], needle, k) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* One DER INTEGER at *p into a 32-byte big-endian scalar; the next TLV after
 * it in *p. */
static void der_int32(const uint8_t **p, uint8_t out[32])
{
    const uint8_t *q   = *p;
    uint8_t        len = q[1];
    const uint8_t *v   = &q[2];

    TEST_ASSERT_EQUAL_HEX8(0x02, q[0]);
    while (len > 32u) {
        TEST_ASSERT_EQUAL_HEX8(0x00, *v);
        v++;
        len--;
    }
    memset(out, 0, 32u);
    memcpy(&out[32u - len], v, len);
    *p = &q[2u + q[1]];
}

/* The certificate's TBS (offset and length) and its signature as r||s. */
static void split_cert(const uint8_t *doc, uint16_t total, uint16_t *tbs_off,
                       uint16_t *tbs_len, uint8_t sig[64])
{
    const uint8_t *p;
    uint16_t       alg_len;

    TEST_ASSERT_EQUAL_HEX8(0x30, doc[0]);
    TEST_ASSERT_EQUAL_HEX8(0x82, doc[1]);
    *tbs_off = 4u;
    *tbs_len = der_tlv(&doc[4], (uint16_t)(total - 4u), 0u);
    TEST_ASSERT_NOT_EQUAL(0u, *tbs_len);
    alg_len = der_tlv(&doc[4u + *tbs_len], (uint16_t)(total - 4u - *tbs_len), 0u);
    TEST_ASSERT_NOT_EQUAL(0u, alg_len);
    p = &doc[4u + *tbs_len + alg_len];
    TEST_ASSERT_EQUAL_HEX8(0x03, p[0]);   /* BIT STRING */
    TEST_ASSERT_EQUAL_HEX8(0x00, p[2]);   /* no unused bits */
    TEST_ASSERT_EQUAL_HEX8(0x30, p[3]);   /* Ecdsa-Sig-Value */
    p = &p[5];
    der_int32(&p, sig);
    der_int32(&p, &sig[32]);
}

void setUp(void)
{
    memset(uds, 0, sizeof uds);
    uds_burned = 0;
    uds_block  = EFUSE_BLK_KEY0;
    memset(test_nvm, 0, sizeof test_nvm);
    memset(test_eeprom, 0, sizeof test_eeprom);
    memset(test_handoff, 0, sizeof test_handoff);
    memset(nonce, 0xA5, sizeof nonce);
    tfw_attest_reset_state();
    tfw_alias_reset_state();
    tfw_platform_id_init();
}

void tearDown(void) {}

/* ---- a provisioned part mints, and the certificate is the DeviceID's -------- */

static void test_a_burned_uds_mints_an_alias_certificate(void)
{
    uint8_t  doc[CERT_MAX];
    uint16_t total = mint_and_page(doc);

    TEST_ASSERT_TRUE(total > 4u);
    TEST_ASSERT_EQUAL_HEX8(0x30, doc[0]);
    TEST_ASSERT_EQUAL_UINT16(total, der_tlv(doc, total, 0u));
}

static void test_the_subject_key_is_the_deviceid_of_the_uds(void)
{
    static const uint8_t BITSTR[] = { 0x03, 0x42, 0x00, 0x04 };
    uint8_t  doc[CERT_MAX];
    uint16_t total = mint_and_page(doc);
    int      at    = find(doc, total, BITSTR, (uint16_t)sizeof BITSTR);

    TEST_ASSERT_TRUE(at >= 0);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UDS_PUB, &doc[at + (int)sizeof BITSTR], 64);
}

static void test_the_certificate_verifies_under_the_deviceid(void)
{
    uint8_t  doc[CERT_MAX];
    uint8_t  sig[64], digest[TFW_SHA256_LEN];
    uint16_t tbs_off, tbs_len;
    uint16_t total = mint_and_page(doc);

    split_cert(doc, total, &tbs_off, &tbs_len, sig);
    tfw_sha256(&doc[tbs_off], tbs_len, digest);
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(UDS_PUB, digest, 32u, sig, uECC_secp256r1()));
    doc[tbs_off + tbs_len / 2u] ^= 0x01u;
    tfw_sha256(&doc[tbs_off], tbs_len, digest);
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(UDS_PUB, digest, 32u, sig, uECC_secp256r1()));
}

static void test_the_flags_are_clear_on_this_tier(void)
{
    uint8_t  doc[CERT_MAX];
    uint16_t total = mint_and_page(doc);

    TEST_ASSERT_TRUE(find(doc, total, TCB_CLEAR, (uint16_t)sizeof TCB_CLEAR) >= 0);
    TEST_ASSERT_EQUAL_INT(-1, find(doc, total, FLAGS_NOT_SECURE,
                                   (uint16_t)sizeof FLAGS_NOT_SECURE));
}

/* ---- no UDS, no key to certify ------------------------------------------------ */

static void test_no_uds_is_not_provisioned_and_no_certificate(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t len = 0u, page = 1u;

    boot_with((uint8_t)TFW_CRYPTO_SECURE_ELEMENT, 0x5A);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, run(nonce, TFW_ALIAS_NONCE_LEN, out, &len));
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(&page, 1u, out, &len));
}

/* ---- the possession request, signed with the same key -------------------------- */

static void test_attest_csr_signs_with_the_deviceid(void)
{
    uint8_t           doc[CERT_MAX];
    uint8_t           out[TFW_MAX_PAYLOAD];
    uint8_t           measurement[TFW_SHA256_LEN], digest[TFW_SHA256_LEN];
    tfw_alias_parts_t p;
    tfw_reader_t      r;
    tfw_writer_t      w;

    (void)mint_and_page(doc);
    tfw_reader_init(&r, nonce, TFW_ALIAS_NONCE_LEN);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cmd(&r, &w));
    TEST_ASSERT_EQUAL_UINT8(64u, tfw_writer_len(&w));

    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_measurement_for(nonce, measurement));
    p.nonce   = nonce;
    p.ueid    = tfw_attest_device_id();
    p.fw_hash = measurement;
    p.pubkey  = UDS_PUB;
    p.sig     = NULL;
    p.tier    = tfw_crypto_tier();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri_digest(&p, digest));
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(UDS_PUB, digest, 32u, out, uECC_secp256r1()));
    digest[0] ^= 0x01u;
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(UDS_PUB, digest, 32u, out, uECC_secp256r1()));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_burned_uds_mints_an_alias_certificate);
    RUN_TEST(test_the_subject_key_is_the_deviceid_of_the_uds);
    RUN_TEST(test_the_certificate_verifies_under_the_deviceid);
    RUN_TEST(test_the_flags_are_clear_on_this_tier);
    RUN_TEST(test_no_uds_is_not_provisioned_and_no_certificate);
    RUN_TEST(test_attest_csr_signs_with_the_deviceid);
    return UNITY_END();
}
