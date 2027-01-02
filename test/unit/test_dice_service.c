/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The secure-world DICE service (#590 slice b) on host.
 *
 * The DeviceID reference is today's non-secure path, linked beside the
 * service: the soft root's P-256 identity (src/crypto/soft/id_p256.c) over this
 * suite's own seed handoff, and SEED_PUB is the point test_soft_id_p256 pins
 * for the fixed UDS 00..1F. The alias reference is the same P-256 derivation
 * over HMAC-SHA256(CDI, TFW_DICE_ALIAS_LABEL), and alias.c's TBS digest and
 * certificate signed with it: the alias key is never the DeviceID key.
 *
 * Built twice (mk/host.mk): over the version 1 template, and as
 * test_dice_service_v3 over the version 3 template a TF-M build's partition
 * links, with the layers "fw" and "s" (#1555). TFWT_S_LAYER says which.
 */
#include <stddef.h>
#include <string.h>
#include "unity.h"
#include "uECC.h"
#include "tfw/crypto.h"
#include "tfw/protocol.h"
#include "sha256.h"
#include "deviceid_p256.h"
#include "handoff.h"
#include "id.h"
#include "../../src/caps/alias.h"
#include "../../src/caps/attest.h"
#include "../../src/tz/dice_service.h"
#include "../../src/tz/tfm/dice_boot_record.h"
#include "../../src/tz/tfm/dice_partition.h"
#include "uccs_vectors.h"

static uint8_t UDS[32];
static uint8_t CDI[32];
static uint8_t UEID[TFW_ATTEST_ID_LEN];
static uint8_t FW_HASH[32];
static uint8_t S_HASH[32];
static uint8_t NONCE[32];
static uint8_t DIGEST[32];

static const uint8_t SEED_PUB[64] = {
    0xC4,0x57,0x5D,0x64,0xA4,0xD8,0x9A,0x2A,0x53,0x2B,0x03,0x82,0xF3,0xA0,0x02,0xA2,
    0xB7,0x8D,0x4E,0xCB,0xC1,0x70,0x50,0x7E,0xDE,0x97,0x91,0xEB,0xFC,0xC9,0x7F,0x0E,
    0x55,0x4D,0xFC,0xFD,0x69,0x4E,0x65,0x91,0x04,0xB0,0xDE,0xEE,0xAC,0xCE,0x0C,0x47,
    0x00,0x2A,0x51,0x6E,0xA8,0xE5,0xF0,0xCE,0x96,0x22,0x0E,0x84,0x1C,0xC7,0x5C,0xA6
};

/* ---- the non-secure path's environment ---------------------------------- */

uint8_t tfw_boot_handoff_device_seed(uint8_t out[32])
{
    tfw_hmac_sha256(UDS, 32u, (const uint8_t *)TFW_DEVICEID_LABEL,
                    TFW_DEVICEID_LABEL_LEN, out);
    return 1u;
}

/* alias.c's mint and command reach these; the provider is the soft P-256 root. */
tfw_status_t tfw_crypto_pubkey(uint8_t out[64]) { return tfw_soft_id_pubkey(out); }
tfw_status_t tfw_crypto_sign(const uint8_t digest[32], uint8_t sig[64], uint8_t *alg)
{
    return tfw_soft_id_sign(CDI, digest, sig, alg);
}
tfw_crypto_tier_t tfw_crypto_tier(void) { return TFW_CRYPTO_SOFTWARE; }
void tfw_attest_measurement(uint8_t out[TFW_SHA256_LEN]) { memcpy(out, FW_HASH, 32u); }
const uint8_t *tfw_attest_device_id(void) { return UEID; }
const uint8_t *tfw_attest_fw_hash(void) { return FW_HASH; }

/* No application: the mint reads its evidence once (#1555 slice 3). */
tfw_status_t tfw_app_runner_evidence(uint8_t out[32])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

/* What BL2's boot record says, for src/tz/tfm/dice_inputs_dev.c. */
static tfw_dice_boot_record_t s_record;
static tfw_status_t           s_record_status;

tfw_status_t tfw_dice_boot_record_hashes(tfw_dice_boot_record_t *out)
{
    *out = s_record;
    return s_record_status;
}

/* ---- helpers ------------------------------------------------------------- */

static void init_service(void)
{
    tfw_dice_inputs_t in = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, S_HASH };
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_service_init(&in));
}

/* The alias seed the service must derive from CDI. */
static void alias_seed_ref(uint8_t out[32])
{
    tfw_hmac_sha256(CDI, 32u, (const uint8_t *)TFW_DICE_ALIAS_LABEL,
                    TFW_DICE_ALIAS_LABEL_LEN, out);
}

/* The whole alias certificate for NONCE, signed with the alias key. */
static uint16_t reference_cert(uint8_t *buf, uint16_t cap, uint8_t digest[32],
                               uint8_t sig[64])
{
    uint8_t pub[64], seed[32], dev[32], hwmodel[TFW_ALIAS_HWMODEL_LEN], got = 0u;
    uint16_t total = 0u, off = 0u;
    tfw_alias_parts_t p = { NONCE, UEID, FW_HASH, FW_HASH, NULL, hwmodel, pub, sig, TFW_CRYPTO_SOFTWARE, S_HASH };

    tfw_alias_hwmodel(TFW_CRYPTO_SOFTWARE, hwmodel);

    /* The anchored chain: the alias key is the subject, the DeviceID key
     * signs the TBS. */
    alias_seed_ref(seed);
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_handoff_device_seed(dev));
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, pub));
    memset(sig, 0, 64u);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, digest));
    TEST_ASSERT_TRUE(tfw_deviceid_p256_sign(dev, digest, sig));
    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cert(&p, off, buf + off, 200u, &total, &got));
        TEST_ASSERT_TRUE(total <= cap);
        off = (uint16_t)(off + got);
    } while (off < total);
    return total;
}

/* The whole alias certificate the service serves for NONCE, page by page. */
static uint32_t service_cert(uint8_t *buf, uint32_t cap, uint32_t page)
{
    tfw_dice_cert_page_t r;
    uint32_t             off = 0u;

    do {
        memcpy(r.nonce, NONCE, sizeof r.nonce);
        r.off = off;
        r.out = buf + off;
        r.cap = page;
        TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_cert(&r));
        TEST_ASSERT_TRUE(r.got > 0u && r.got <= page && r.total <= cap);
        off += r.got;
    } while (off < r.total);
    return r.total;
}

/* One page request with total/got preset to a marker a refusal must leave. */
static tfw_dice_cert_page_t s_page;
static tfw_status_t cert_page(uint8_t *out, uint32_t cap, uint32_t off)
{
    memcpy(s_page.nonce, NONCE, sizeof s_page.nonce);
    s_page.off   = off;
    s_page.out   = out;
    s_page.cap   = cap;
    s_page.total = 0xEEEEEEEEu;
    s_page.got   = 0xEEEEEEEEu;
    return tfw_dice_alias_cert(&s_page);
}

/* Where the 32 bytes at needle start in hay; n when they are not in it. */
static size_t find(const uint8_t *hay, size_t n, const uint8_t *needle)
{
    for (size_t i = 0u; i + 32u <= n; i++) {
        if (memcmp(hay + i, needle, 32u) == 0) {
            return i;
        }
    }
    return n;
}

static int contains(const uint8_t *hay, size_t n, const uint8_t *needle)
{
    return find(hay, n, needle) != n;
}

/* The length of a certificate up to the end of its TBSCertificate. */
static size_t tbs_end(const uint8_t *cert)
{
    TEST_ASSERT_EQUAL_HEX8(0x30u, cert[4]);
    TEST_ASSERT_EQUAL_HEX8(0x82u, cert[5]);
    return 8u + ((size_t)cert[6] << 8 | cert[7]);
}

void setUp(void)
{
    for (uint8_t i = 0u; i < sizeof UDS; i++) { UDS[i] = i; }
    memset(CDI, 0xD0, sizeof CDI);
    memset(UEID, 0x5A, sizeof UEID);
    memset(FW_HASH, 0x27, sizeof FW_HASH);
    memset(S_HASH, 0x53, sizeof S_HASH);
    memcpy(s_record.non_secure, FW_HASH, sizeof FW_HASH);
    memcpy(s_record.secure, S_HASH, sizeof S_HASH);
    s_record_status = TFW_OK;
    for (uint8_t i = 0u; i < sizeof NONCE; i++) { NONCE[i] = (uint8_t)(0xA0u + i); }
    tfw_sha256((const uint8_t *)"dice-590b", 9u, DIGEST);
    init_service();
}

void tearDown(void)
{
    tfw_dice_service_clear();
}

/* ---- same bytes as the non-secure path ---------------------------------- */

static void test_deviceid_pub_is_the_non_secure_deviceid(void)
{
    uint8_t got[64], ref[64];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_deviceid_pub(got, sizeof got));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_soft_id_pubkey(ref));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, got, 64);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(SEED_PUB, got, 64);
}

static void test_alias_pub_is_the_cdi_derived_key(void)
{
    uint8_t got[64], ref[64], seed[32];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_pub(got, sizeof got));
    alias_seed_ref(seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, ref));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, got, 64);
    TEST_ASSERT_NOT_EQUAL(0, memcmp(SEED_PUB, got, 64));
}

static void test_alias_cert_is_the_reference_chain(void)
{
    static uint8_t ref[1024], got[1024];
    uint8_t        digest[32], sig[64];
    uint16_t       n = reference_cert(ref, sizeof ref, digest, sig);

    TEST_ASSERT_EQUAL_UINT32(n, service_cert(got, sizeof got, 255u));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, got, n);
    memset(got, 0, sizeof got);
    TEST_ASSERT_EQUAL_UINT32(n, service_cert(got, sizeof got, 17u));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, got, n);
}

static void test_alias_cert_verifies_under_the_deviceid_pub_only(void)
{
    static uint8_t ref[1024], got[1024];
    uint8_t        digest[32], sig[64], dev[64], alias[64];
    uint16_t       n = reference_cert(ref, sizeof ref, digest, sig);

    TEST_ASSERT_EQUAL_UINT32(n, service_cert(got, sizeof got, 255u));
    TEST_ASSERT_TRUE(contains(got, n, sig));
    TEST_ASSERT_TRUE(contains(got, n, sig + 32));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_deviceid_pub(dev, sizeof dev));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_pub(alias, sizeof alias));
    TEST_ASSERT_TRUE(uECC_verify(dev, digest, 32u, sig, uECC_secp256r1()));
    TEST_ASSERT_FALSE(uECC_verify(alias, digest, 32u, sig, uECC_secp256r1()));
}

static void test_alias_cert_subject_is_the_alias_pub(void)
{
    static uint8_t got[1024];
    uint8_t        dev[64], alias[64];
    uint32_t       n = service_cert(got, sizeof got, 255u);

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_deviceid_pub(dev, sizeof dev));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_pub(alias, sizeof alias));
    TEST_ASSERT_TRUE(contains(got, n, alias));
    TEST_ASSERT_TRUE(contains(got, n, alias + 32));
    TEST_ASSERT_FALSE(contains(got, n, dev));
    TEST_ASSERT_FALSE(contains(got, n, dev + 32));
}

/* The core clamps the caller's cap to TFW_DICE_PAGE_MAX; a cap
 * cut to its low byte would give 256 an empty page and 300 a 44-byte one. */
static void test_a_cap_past_page_max_returns_one_full_page(void)
{
    static const uint32_t caps[] = { 256u, 300u, 1024u };
    static uint8_t        ref[1024], buf[1024];
    uint8_t               digest[32], sig[64];
    uint16_t              n = reference_cert(ref, sizeof ref, digest, sig);
    size_t                i;

    TEST_ASSERT_TRUE(n > TFW_DICE_PAGE_MAX);
    for (i = 0u; i < sizeof caps / sizeof caps[0]; i++) {
        memset(buf, 0xEE, sizeof buf);
        TEST_ASSERT_EQUAL(TFW_OK, cert_page(buf, caps[i], 0u));
        TEST_ASSERT_EQUAL_UINT32(n, s_page.total);
        TEST_ASSERT_EQUAL_UINT32(TFW_DICE_PAGE_MAX, s_page.got);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, buf, TFW_DICE_PAGE_MAX);
        TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf + TFW_DICE_PAGE_MAX,
                                    sizeof buf - TFW_DICE_PAGE_MAX);
    }
}

static void test_alias_sign_is_the_alias_key_signature(void)
{
    uint8_t got[64], ref[64], seed[32];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_sign(DIGEST, 32u, got, sizeof got));
    alias_seed_ref(seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_sign(seed, DIGEST, ref));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, got, 64);
}

/* ---- a signature verifies under the alias key --------------------------- */

static void test_alias_sign_verifies_under_the_alias_pub(void)
{
    uint8_t pub[64], sig[64], other[32];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_pub(pub, sizeof pub));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_sign(DIGEST, 32u, sig, sizeof sig));
    TEST_ASSERT_TRUE(uECC_verify(pub, DIGEST, 32u, sig, uECC_secp256r1()));
    memcpy(other, DIGEST, sizeof other);
    other[0] ^= 1u;
    TEST_ASSERT_FALSE(uECC_verify(pub, other, 32u, sig, uECC_secp256r1()));
}

/* Codex round 1 on #592: the sign call is no DeviceID signing oracle. */
static void test_alias_sign_does_not_verify_under_the_deviceid_pub(void)
{
    uint8_t dev[64], sig[64];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_deviceid_pub(dev, sizeof dev));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_sign(DIGEST, 32u, sig, sizeof sig));
    TEST_ASSERT_FALSE(uECC_verify(dev, DIGEST, 32u, sig, uECC_secp256r1()));
}

static void test_alias_sign_before_alias_derivation_is_refused_untouched(void)
{
    uint8_t           buf[64];
    tfw_dice_inputs_t no_cdi = { UDS, NULL, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, S_HASH };

    tfw_dice_service_clear();
    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_alias_sign(DIGEST, 32u, buf, 64u));
    /* An init without a CDI derives no alias key, so still nothing is signed. */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_service_init(&no_cdi));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_alias_sign(DIGEST, 32u, buf, 64u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
}

/* ---- NULL and short buffers: refused, nothing written -------------------- */

static void test_null_and_short_buffers_are_refused_untouched(void)
{
    uint8_t buf[300];

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_deviceid_pub(NULL, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_deviceid_pub(buf, 63u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_deviceid_pub(buf, 0u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_pub(NULL, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_pub(buf, 63u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(NULL, 32u, buf, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(DIGEST, 31u, buf, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(DIGEST, 33u, buf, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(DIGEST, 32u, NULL, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(DIGEST, 32u, buf, 63u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_cert(NULL));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, cert_page(NULL, 255u, 0u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, cert_page(buf, 0u, 0u));
    /* Past the certificate's end, and past what an offset can name. */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, cert_page(buf, 255u, 4000u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, cert_page(buf, 255u, 70000u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.total);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.got);
}

static void test_before_init_is_not_provisioned_untouched(void)
{
    uint8_t buf[255];

    tfw_dice_service_clear();
    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_deviceid_pub(buf, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_alias_pub(buf, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_alias_sign(DIGEST, 32u, buf, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, cert_page(buf, sizeof buf, 0u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.total);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.got);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_service_init(NULL));
}

/* ---- no answer carries the CDI, the seed or the scalar ------------------- */

static void test_no_answer_carries_a_secret(void)
{
    static uint8_t out[1024];
    uint8_t        seed[32], d[32], aseed[32], ad[32];
    uint32_t       n;

    TEST_ASSERT_EQUAL(1u, tfw_boot_handoff_device_seed(seed));
    TEST_ASSERT_TRUE(tfw_deviceid_p256_scalar(seed, d));
    alias_seed_ref(aseed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_scalar(aseed, ad));

    memset(out, 0, sizeof out);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_deviceid_pub(out, 64u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_pub(out + 64u, 64u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_sign(DIGEST, 32u, out + 128u, 64u));
    n = 192u + service_cert(out + 192u, sizeof out - 192u, 255u);
    TEST_ASSERT_FALSE(contains(out, n, CDI));
    TEST_ASSERT_FALSE(contains(out, n, seed));
    TEST_ASSERT_FALSE(contains(out, n, d));
    TEST_ASSERT_FALSE(contains(out, n, aseed));
    TEST_ASSERT_FALSE(contains(out, n, ad));
    TEST_ASSERT_FALSE(contains(out, n, UDS));
}

/* dice_service.c:47-48: a refused init clears the service first, so the last good one is gone. */
static void test_an_init_without_a_uds_is_refused_and_forgets_the_last_one(void)
{
    uint8_t           buf[64];
    tfw_dice_inputs_t in = { NULL, CDI, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, S_HASH };

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_service_init(&in));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_deviceid_pub(buf, 64u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
}

/* dice_service.c:48: the in->ueid == NULL clause. */
static void test_an_init_without_a_ueid_is_refused(void)
{
    uint8_t           buf[64];
    tfw_dice_inputs_t in = { UDS, CDI, NULL, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, S_HASH };

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_service_init(&in));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_alias_pub(buf, 64u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
}

/* dice_service.c:49: the in->fw_hash == NULL clause. */
static void test_an_init_without_a_fw_hash_is_refused(void)
{
    uint8_t           buf[255];
    tfw_dice_inputs_t in = { UDS, CDI, UEID, NULL, TFW_CRYPTO_SOFTWARE, 0u, S_HASH };

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_service_init(&in));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, cert_page(buf, 255u, 0u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.total);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.got);
}

/* dice_service.c:121: TFW_NS_CHECK(sig, cap) with cap 0. */
static void test_alias_sign_into_a_zero_cap_is_refused(void)
{
    uint8_t buf[64];

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(DIGEST, 32u, buf, 0u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
}

/* dice_service.c:90, 120-121 and 156: the wrap clause of the host TFW_NS_CHECK; never dereferenced. */
static void test_a_buffer_that_wraps_the_address_space_is_refused(void)
{
    uint8_t        buf[64];
    uint8_t       *hi_out  = (uint8_t *)(UINTPTR_MAX - 31u);
    const uint8_t *hi_in   = (const uint8_t *)(UINTPTR_MAX - 15u);
    uint8_t       *hi_page = (uint8_t *)(UINTPTR_MAX - 99u);

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_deviceid_pub(hi_out, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_pub(hi_out, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(hi_in, 32u, buf, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_alias_sign(DIGEST, 32u, hi_out, 64u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, cert_page(hi_page, 255u, 0u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.total);
    TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.got);
}

/* ---- the secure side's layer (#1555) --------------------------------------- */

/* One changed bit of the secure image's hash changes "s" and no other byte the
 * DeviceID key signs; of the non-secure image's, "fw" and no other. */
static void test_the_secure_side_is_a_layer_of_its_own(void)
{
    static uint8_t a[1024], b[1024];
    uint8_t *const hashes[] = { S_HASH, FW_HASH };
    uint32_t       n        = service_cert(a, sizeof a, 255u);
    size_t         s_at     = find(a, n, S_HASH);

    TEST_ASSERT_TRUE(contains(a, n, FW_HASH));
    if (!TFWT_S_LAYER) {
        /* Version 1 has one measurement, the non-secure image's. */
        TEST_ASSERT_EQUAL_UINT32(n, s_at);
        S_HASH[0] ^= 1u;
        init_service();
        TEST_ASSERT_EQUAL_UINT32(n, service_cert(b, sizeof b, 255u));
        TEST_ASSERT_EQUAL_HEX8_ARRAY(a, b, n);
        return;
    }
    TEST_ASSERT_TRUE(s_at < tbs_end(a));
    for (size_t i = 0u; i < 2u; i++) {
        size_t at = find(a, n, hashes[i]);

        hashes[i][0] ^= 1u;
        init_service();
        (void)service_cert(b, sizeof b, 255u);
        TEST_ASSERT_EQUAL_HEX8(a[at] ^ 1u, b[at]);
        b[at] ^= 1u;
        /* The signed part, past the outer header: that one's length follows
         * the signature's, whose DER integers are 32 or 33 bytes. */
        TEST_ASSERT_EQUAL_HEX8_ARRAY(a + 4, b + 4, tbs_end(a) - 4u);
        hashes[i][0] ^= 1u;
    }
}

/* Without the secure image's hash there is no version 3 certificate and no
 * CSR, never one with zeros; version 1 does not name it. */
static void test_no_secure_hash_mints_no_certificate_with_the_layer(void)
{
    tfw_dice_inputs_t in = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, NULL };
    uint8_t           buf[255], sig[64], pub[64];
    tfw_status_t      want = TFWT_S_LAYER ? TFW_ERR_BAD_STATE : TFW_OK;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_service_init(&in));
    memset(buf, 0xEE, sizeof buf);
    memset(sig, 0xEE, sizeof sig);
    TEST_ASSERT_EQUAL(want, cert_page(buf, sizeof buf, 0u));
    TEST_ASSERT_EQUAL(want, tfw_dice_core_csr(NONCE, sig));
    if (TFWT_S_LAYER) {
        TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
        TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, sig, sizeof sig);
        TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.total);
        TEST_ASSERT_EQUAL_HEX32(0xEEEEEEEEu, s_page.got);
    }
    /* The keys stay: the record was refused, not the crypto provider. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_alias_pub(pub, sizeof pub));
}

/* The hash of an earlier start does not outlive it. */
static void test_a_later_init_without_the_secure_hash_forgets_it(void)
{
    static uint8_t    buf[255];
    tfw_dice_inputs_t in = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, NULL };

    TEST_ASSERT_EQUAL(TFW_OK, cert_page(buf, sizeof buf, 0u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_service_init(&in));
    TEST_ASSERT_EQUAL(TFWT_S_LAYER ? TFW_ERR_BAD_STATE : TFW_OK, cert_page(buf, sizeof buf, 0u));
}

/* The partition's inputs take each image's hash from its own component. */
static void test_the_partition_takes_both_hashes_from_the_boot_record(void)
{
    static uint8_t got[1024];
    uint32_t       n;
    size_t         fw_at, s_at;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_partition_inputs());
    n     = service_cert(got, sizeof got, 255u);
    fw_at = find(got, n, FW_HASH);
    s_at  = find(got, n, S_HASH);
    TEST_ASSERT_TRUE(fw_at < n);
    TEST_ASSERT_EQUAL(TFWT_S_LAYER, s_at < n);
    TEST_ASSERT_TRUE(s_at > fw_at);
}

/* A record the reader refuses mints no certificate with the layers in it, and
 * the version 1 certificate it always minted, whose zeros match no image. */
static void test_a_refused_boot_record_mints_no_certificate_with_the_layer(void)
{
    static const uint8_t zero[32];
    static uint8_t       got[1024];
    uint8_t              sig[64];
    uint32_t             n;

    memset(&s_record, 0, sizeof s_record);
    s_record_status = TFW_ERR_BAD_STATE;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_partition_inputs());
    if (TFWT_S_LAYER) {
        memset(got, 0xEE, sizeof got);
        TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, cert_page(got, 255u, 0u));
        TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, got, sizeof got);
        TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, tfw_dice_core_csr(NONCE, sig));
        return;
    }
    n = service_cert(got, sizeof got, 255u);
    TEST_ASSERT_TRUE(contains(got, n, zero));
}

/* The certificate of each template is the pinned vector, byte for byte. */
static void test_the_certificate_is_the_pinned_vector(void)
{
    static const uint8_t v_nonce[]  = TFWV_UCCS_NONCE;
    static const uint8_t v_ueid[]   = TFWV_UCCS_UEID;
    static const uint8_t v_fw[]     = TFWV_UCCS_FWHASH;
    static const uint8_t v_s[]      = TFWV_UCCS_SHASH;
    static const uint8_t v_hw[]     = TFWV_UCCS_HWMODEL;
    static const uint8_t v_pub[]    = TFWV_ALIAS_PUBKEY;
    static const uint8_t v_sig[]    = TFWV_ALIAS_CERT_SIG;
    static const uint8_t v_v1[]     = TFWV_ALIAS_CERT;
    static const uint8_t v_v3[]     = TFWV_ALIAS_V3_FW_S_CERT;
    static uint8_t       got[1024];
    const uint8_t       *want = TFWT_S_LAYER ? v_v3 : v_v1;
    uint16_t             len  = TFWT_S_LAYER ? TFWV_ALIAS_V3_FW_S_CERT_LEN : TFWV_ALIAS_CERT_LEN;
    uint16_t             off = 0u, total = 0u;
    uint8_t              n = 0u;
    tfw_alias_parts_t    p = { v_nonce, v_ueid, v_fw, v_fw, NULL, v_hw, v_pub, v_sig,
                               TFW_CRYPTO_SECURE_ELEMENT, v_s };

    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cert(&p, off, got + off, 255u, &total, &n));
        TEST_ASSERT_TRUE(n > 0u && total < sizeof got - 255u);
        off = (uint16_t)(off + n);
    } while (off < total);
    TEST_ASSERT_EQUAL_UINT16(len, total);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, len);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_deviceid_pub_is_the_non_secure_deviceid);
    RUN_TEST(test_alias_pub_is_the_cdi_derived_key);
    RUN_TEST(test_alias_cert_is_the_reference_chain);
    RUN_TEST(test_alias_cert_verifies_under_the_deviceid_pub_only);
    RUN_TEST(test_alias_cert_subject_is_the_alias_pub);
    RUN_TEST(test_a_cap_past_page_max_returns_one_full_page);
    RUN_TEST(test_alias_sign_is_the_alias_key_signature);
    RUN_TEST(test_alias_sign_verifies_under_the_alias_pub);
    RUN_TEST(test_alias_sign_does_not_verify_under_the_deviceid_pub);
    RUN_TEST(test_alias_sign_before_alias_derivation_is_refused_untouched);
    RUN_TEST(test_null_and_short_buffers_are_refused_untouched);
    RUN_TEST(test_before_init_is_not_provisioned_untouched);
    RUN_TEST(test_no_answer_carries_a_secret);
    RUN_TEST(test_an_init_without_a_uds_is_refused_and_forgets_the_last_one);
    RUN_TEST(test_an_init_without_a_ueid_is_refused);
    RUN_TEST(test_an_init_without_a_fw_hash_is_refused);
    RUN_TEST(test_alias_sign_into_a_zero_cap_is_refused);
    RUN_TEST(test_a_buffer_that_wraps_the_address_space_is_refused);
    RUN_TEST(test_the_secure_side_is_a_layer_of_its_own);
    RUN_TEST(test_no_secure_hash_mints_no_certificate_with_the_layer);
    RUN_TEST(test_a_later_init_without_the_secure_hash_forgets_it);
    RUN_TEST(test_the_partition_takes_both_hashes_from_the_boot_record);
    RUN_TEST(test_a_refused_boot_record_mints_no_certificate_with_the_layer);
    RUN_TEST(test_the_certificate_is_the_pinned_vector);
    return UNITY_END();
}
