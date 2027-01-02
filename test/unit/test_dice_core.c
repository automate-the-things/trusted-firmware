/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core (#608 slice 1) on host.
 *
 * Over the soft provider the core answers test_dice_service's vectors: the
 * DeviceID point test_soft_id_p256 pins for the UDS 00..1F, the alias key over
 * HMAC-SHA256(CDI, TFW_DICE_ALIAS_LABEL), and alias.c's certificate signed by
 * the DeviceID key.
 *
 * Over a counting provider, which wraps the soft one, the suite counts every
 * step each operation takes and makes each step refuse in turn: a refusal is
 * TFW_ERR_CRYPTO, writes nothing and clears the core. In marking mode the
 * provider alters every output it gives (the hash, each point, each
 * signature), so an answer that still matches the marked value can only have
 * come through the provider: no hash, MAC or P-256 step runs outside it.
 */
#include <stddef.h>
#include <string.h>
#include "unity.h"
#include "uECC.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "tfw/reader.h"
#include "tfw/writer.h"
#include "sha256.h"
#include "deviceid_p256.h"
#include "../../src/caps/alias.h"
#include "../../src/caps/attest.h"
#include "../../src/caps/csr.h"
#include "../../src/core/app_runner.h"
#include "../../src/core/handoff.h"
#include "../../src/core/platform_id.h"
#include "../../src/tz/dice_core.h"
#include "../../src/tz/dice_crypto.h"

static uint8_t UDS[32];
static uint8_t CDI[32];
static uint8_t UEID[TFW_ATTEST_ID_LEN];
static uint8_t FW_HASH[32];
static uint8_t NONCE[32];
static uint8_t DIGEST[32];

static const uint8_t SEED_PUB[64] = {
    0xC4,0x57,0x5D,0x64,0xA4,0xD8,0x9A,0x2A,0x53,0x2B,0x03,0x82,0xF3,0xA0,0x02,0xA2,
    0xB7,0x8D,0x4E,0xCB,0xC1,0x70,0x50,0x7E,0xDE,0x97,0x91,0xEB,0xFC,0xC9,0x7F,0x0E,
    0x55,0x4D,0xFC,0xFD,0x69,0x4E,0x65,0x91,0x04,0xB0,0xDE,0xEE,0xAC,0xCE,0x0C,0x47,
    0x00,0x2A,0x51,0x6E,0xA8,0xE5,0xF0,0xCE,0x96,0x22,0x0E,0x84,0x1C,0xC7,0x5C,0xA6
};

/* ---- alias.c's environment: its mint and command are not reached -------- */

/* The soft tier attest.c and csr.c sign through: its root key is the DeviceID
 * key, the UDS's HMAC seed, signing deterministically. */
static void soft_root(uint8_t dev[32])
{
    tfw_hmac_sha256(UDS, 32u, (const uint8_t *)TFW_DEVICEID_LABEL,
                    TFW_DEVICEID_LABEL_LEN, dev);
}
tfw_status_t tfw_crypto_pubkey(uint8_t out[64])
{
    uint8_t dev[32];

    soft_root(dev);
    return tfw_deviceid_p256_public(dev, out) ? TFW_OK : TFW_ERR_CRYPTO;
}
tfw_status_t tfw_crypto_sign(const uint8_t digest[32], uint8_t sig[64], uint8_t *alg)
{
    uint8_t dev[32];

    soft_root(dev);
    if (!tfw_deviceid_p256_sign(dev, digest, sig)) {
        return TFW_ERR_CRYPTO;
    }
    *alg = TFW_ALG_ECDSA_P256_SHA256;
    return TFW_OK;
}
tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}
#define BOOT   0x01020304u
#define UPTIME 0x0A0B0C0Du
tfw_status_t tfw_crypto_counter(uint8_t idx, uint32_t *out)
{
    (void)idx;
    *out = BOOT;
    return TFW_OK;
}
tfw_ms_t tfw_hal_millis(void) { return (tfw_ms_t)UPTIME; }
tfw_crypto_tier_t tfw_crypto_tier(void) { return TFW_CRYPTO_SOFTWARE; }
/* attest.c's sources: the platform serial is the UEID, and the handoff's
 * measurement the firmware hash; no application evidence. */
const uint8_t *tfw_platform_id_serial(void) { return UEID; }
const uint8_t *tfw_boot_handoff_measurement(void) { return FW_HASH; }
const uint8_t *tfw_boot_handoff_fw_hash(void) { return FW_HASH; }
tfw_status_t tfw_app_runner_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

/* ---- the counting provider ----------------------------------------------- */

enum { OP_SHA, OP_DERIVE, OP_PUBLIC, OP_SIGN, OP_COUNT };

static unsigned s_calls[OP_COUNT];
static unsigned s_clears;
static int      s_fail_op = -1;   /* the op that refuses, -1 for none */
static unsigned s_fail_nth;       /* on its nth call, 1-based */
static uint8_t  s_mark;
static uint8_t  s_signed[TFW_DICE_KEY_COUNT][32];  /* the last digest per key */
static uint8_t  s_sig_out[TFW_DICE_KEY_COUNT][64]; /* the last signature given */
static uint8_t  s_derived_from[TFW_DICE_KEY_COUNT][32];
static uint8_t  s_derived_label[TFW_DICE_KEY_COUNT][32];
static uint8_t  s_derived_label_len[TFW_DICE_KEY_COUNT];

static uint8_t  s_last_hash[32];
/* The bytes the provider's sha256 was last given, and the structure the
 * core must have built for the DeviceID signature in flight (set by the
 * signing-rule test; NULL means no DeviceID signature is expected). */
static uint8_t        s_last_in[512];
static uint16_t       s_last_in_len;
static const uint8_t *s_want_in;
static uint16_t       s_want_in_len;
static unsigned s_dev_signs, s_dev_unbound;

static int contains(const uint8_t *hay, uint16_t n, const uint8_t *needle, uint16_t m);

static int refuse(int op)
{
    s_calls[op]++;
    return op == s_fail_op && s_calls[op] == s_fail_nth;
}

static void mark(uint8_t *b, uint16_t n, uint8_t m)
{
    if (s_mark) {
        for (uint16_t i = 0u; i < n; i++) { b[i] ^= m; }
    }
}

static tfw_status_t c_sha256(const uint8_t *data, uint16_t len, uint8_t out[32])
{
    if (refuse(OP_SHA)) { return TFW_ERR_CRYPTO; }
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_crypto_soft.sha256(data, len, out));
    mark(out, 32u, 0xFFu);
    memcpy(s_last_hash, out, 32u);
    TEST_ASSERT_TRUE(len <= sizeof s_last_in);
    memcpy(s_last_in, data, len);
    s_last_in_len = len;
    return TFW_OK;
}

static tfw_status_t c_derive(tfw_dice_key_t key, const uint8_t secret[32],
                             const uint8_t *label, uint8_t label_len)
{
    if (refuse(OP_DERIVE)) { return TFW_ERR_CRYPTO; }
    memcpy(s_derived_from[key], secret, 32u);
    memcpy(s_derived_label[key], label, label_len);
    s_derived_label_len[key] = label_len;
    return tfw_dice_crypto_soft.derive(key, secret, label, label_len);
}

static tfw_status_t c_public(tfw_dice_key_t key, uint8_t pub[64])
{
    if (refuse(OP_PUBLIC)) { return TFW_ERR_CRYPTO; }
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_crypto_soft.p256_public(key, pub));
    mark(pub, 64u, 0x5Au);
    return TFW_OK;
}

static tfw_status_t c_sign(tfw_dice_key_t key, const uint8_t digest[32], uint8_t sig[64])
{
    if (refuse(OP_SIGN)) { return TFW_ERR_CRYPTO; }
    memcpy(s_signed[key], digest, 32u);
    /* The signing rule (ADR #15): a DeviceID signature is only ever over the
     * provider's hash, just taken, of bytes the core laid out: the SHA-256 of
     * the bytes sha256 was given must be the digest signed, and those bytes
     * must be the structure the operation in flight builds (the alias TBS or
     * the ATTEST frame), never a digest the caller passed. */
    if (key == TFW_DICE_KEY_DEVICEID) {
        uint8_t h[32];

        s_dev_signs++;
        tfw_sha256(s_last_in, s_last_in_len, h);
        mark(h, 32u, 0xFFu);
        if (memcmp(digest, s_last_hash, 32u) != 0 || memcmp(digest, h, 32u) != 0 ||
            memcmp(digest, DIGEST, 32u) == 0 || s_want_in == NULL ||
            s_last_in_len != s_want_in_len ||
            memcmp(s_last_in, s_want_in, s_want_in_len) != 0) {
            s_dev_unbound++;
        }
    }
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_crypto_soft.p256_sign(key, digest, sig));
    mark(sig, 64u, 0xA5u);
    memcpy(s_sig_out[key], sig, 64u);
    return TFW_OK;
}

static void c_clear(void)
{
    s_clears++;
    tfw_dice_crypto_soft.clear();
}

static const tfw_dice_crypto_t COUNTING = { c_sha256, c_derive, c_public, c_sign, c_clear };

static void reset_counts(void)
{
    memset(s_calls, 0, sizeof s_calls);
    s_clears = 0u;
}

/* ---- helpers ------------------------------------------------------------- */

static tfw_status_t init_with(const tfw_dice_crypto_t *c)
{
    tfw_dice_inputs_t in = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, NULL };
    return tfw_dice_core_init(c, &in);
}

static void seed_ref(const uint8_t *secret, const char *label, uint8_t len,
                     uint8_t out[32])
{
    tfw_hmac_sha256(secret, 32u, (const uint8_t *)label, len, out);
}

/* alias.c's own chain for the given public key: its TBS digest, signed by the
 * DeviceID seed. */
static uint16_t reference_cert(const uint8_t pub[64], uint8_t *buf, uint16_t cap,
                               uint8_t digest[32])
{
    uint8_t  sig[64], dev[32], got = 0u;
    uint16_t total = 0u, off = 0u;
    tfw_alias_parts_t p = { NONCE, UEID, FW_HASH, FW_HASH, NULL, NULL, pub, sig, TFW_CRYPTO_SOFTWARE, NULL };

    seed_ref(UDS, TFW_DEVICEID_LABEL, TFW_DEVICEID_LABEL_LEN, dev);
    memset(sig, 0, sizeof sig);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, digest));
    TEST_ASSERT_TRUE(tfw_deviceid_p256_sign(dev, digest, sig));
    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cert(&p, off, buf + off, 200u, &total, &got));
        TEST_ASSERT_TRUE(total <= cap);
        off = (uint16_t)(off + got);
    } while (off < total);
    return total;
}

static uint16_t core_cert(uint8_t *buf, uint16_t cap, uint8_t page)
{
    uint16_t off = 0u, total = 0u;
    uint8_t  got = 0u;

    do {
        TEST_ASSERT_EQUAL(TFW_OK,
                          tfw_dice_core_alias_cert(NONCE, off, buf + off, page, &total, &got));
        TEST_ASSERT_TRUE(got > 0u && got <= page && total <= cap);
        off = (uint16_t)(off + got);
    } while (off < total);
    return total;
}

static int contains(const uint8_t *hay, uint16_t n, const uint8_t *needle, uint16_t m)
{
    for (uint16_t i = 0u; i + m <= n; i++) {
        if (memcmp(hay + i, needle, m) == 0) { return 1; }
    }
    return 0;
}

void setUp(void)
{
    for (uint8_t i = 0u; i < sizeof UDS; i++) { UDS[i] = i; }
    memset(CDI, 0xD0, sizeof CDI);
    memset(UEID, 0x5A, sizeof UEID);
    memset(FW_HASH, 0x27, sizeof FW_HASH);
    for (uint8_t i = 0u; i < sizeof NONCE; i++) { NONCE[i] = (uint8_t)(0xA0u + i); }
    tfw_sha256((const uint8_t *)"dice-590b", 9u, DIGEST);
    s_fail_op = -1;
    s_fail_nth = 0u;
    s_mark = 0u;
    s_want_in = NULL;
    s_want_in_len = 0u;
    reset_counts();
}

void tearDown(void)
{
    tfw_dice_core_clear();
}

/* ---- the soft provider: the service's vectors ---------------------------- */

static void test_soft_deviceid_pub_is_the_pinned_point(void)
{
    uint8_t pub[64];

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&tfw_dice_crypto_soft));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_deviceid_pub(pub));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(SEED_PUB, pub, 64);
}

static void test_soft_alias_pub_is_the_cdi_derived_key(void)
{
    uint8_t pub[64], ref[64], seed[32];

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&tfw_dice_crypto_soft));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(pub));
    seed_ref(CDI, TFW_DICE_ALIAS_LABEL, TFW_DICE_ALIAS_LABEL_LEN, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, ref));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, pub, 64);
    TEST_ASSERT_FALSE(memcmp(pub, SEED_PUB, 64) == 0);
}

static void test_soft_alias_cert_is_the_reference_chain(void)
{
    uint8_t  pub[64], ref[640], got[640], digest[32];
    uint16_t rn, gn;

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&tfw_dice_crypto_soft));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(pub));
    rn = reference_cert(pub, ref, sizeof ref, digest);
    gn = core_cert(got, sizeof got, 97u);
    TEST_ASSERT_EQUAL_UINT16(rn, gn);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, got, rn);
    gn = core_cert(got, sizeof got, 255u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, got, rn);
}

/* The core bounds the page itself, so a caller may pass on a capacity it was
 * given: out is never written past TFW_DICE_PAGE_MAX bytes. */
static void test_alias_cert_never_writes_past_one_full_page(void)
{
    static const uint32_t caps[] = { TFW_DICE_PAGE_MAX + 1u, 300u, 0xFFFFFFFFu };
    uint8_t  pub[64], ref[640], digest[32], out[TFW_DICE_PAGE_MAX + 16u], g;
    uint16_t rn, t;

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&tfw_dice_crypto_soft));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(pub));
    rn = reference_cert(pub, ref, sizeof ref, digest);
    TEST_ASSERT_TRUE(rn > TFW_DICE_PAGE_MAX);
    for (size_t i = 0u; i < sizeof caps / sizeof caps[0]; i++) {
        memset(out, 0xEE, sizeof out);
        TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_cert(NONCE, 0u, out, caps[i], &t, &g));
        TEST_ASSERT_EQUAL_UINT16(rn, t);
        TEST_ASSERT_EQUAL_UINT8(TFW_DICE_PAGE_MAX, g);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, out, TFW_DICE_PAGE_MAX);
        TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, out + TFW_DICE_PAGE_MAX, sizeof out - TFW_DICE_PAGE_MAX);
    }
}

/* Fixed development inputs on the TrustZone tier (dice_inputs_dev.c): the key
 * sits in the Crypto partition, but a public UDS is no hardware root, so the
 * signed certificate keeps notSecure (87 02 06 40) and the software root
 * type; the same tier without dev_inputs is the hardware root's 87 01 00. */
static void test_dev_inputs_keep_not_secure_on_the_trustzone_tier(void)
{
    static const uint8_t NOT_SECURE[] = { 0x87, 0x02, 0x06, 0x40 };
    static const uint8_t HW_FLAGS[]   = { 0x87, 0x01, 0x00, 0x88 };
    tfw_dice_inputs_t dev = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_TRUSTZONE, 1u, NULL };
    tfw_dice_inputs_t hw  = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_TRUSTZONE, 0u, NULL };
    uint8_t  got[640];
    uint16_t n;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_init(&tfw_dice_crypto_soft, &dev));
    n = core_cert(got, sizeof got, 255u);
    TEST_ASSERT_TRUE(contains(got, n, NOT_SECURE, sizeof NOT_SECURE));
    TEST_ASSERT_FALSE(contains(got, n, HW_FLAGS, sizeof HW_FLAGS));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_init(&tfw_dice_crypto_soft, &hw));
    n = core_cert(got, sizeof got, 255u);
    TEST_ASSERT_FALSE(contains(got, n, NOT_SECURE, sizeof NOT_SECURE));
    TEST_ASSERT_TRUE(contains(got, n, HW_FLAGS, sizeof HW_FLAGS));
}

static void test_soft_alias_sign_verifies_under_the_alias_pub_only(void)
{
    uint8_t sig[64], pub[64];

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&tfw_dice_crypto_soft));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_sign(DIGEST, sig));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(pub));
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, DIGEST, 32u, sig, uECC_secp256r1()));
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(SEED_PUB, DIGEST, 32u, sig, uECC_secp256r1()));
}

static void test_before_init_and_after_clear_is_not_provisioned(void)
{
    uint8_t buf[64];
    uint16_t t = 0u;
    uint8_t  g = 0u;

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_deviceid_pub(buf));
    TEST_ASSERT_EQUAL(TFW_OK, init_with(&COUNTING));
    tfw_dice_core_clear();
    TEST_ASSERT_EQUAL_UINT(1u, s_clears);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_deviceid_pub(buf));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_alias_pub(buf));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_alias_sign(DIGEST, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED,
                      tfw_dice_core_alias_cert(NONCE, 0u, buf, 64u, &t, &g));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
}

static void test_a_null_provider_or_input_is_refused(void)
{
    tfw_dice_inputs_t no_cdi = { UDS, NULL, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, NULL };

    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, init_with(NULL));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_core_init(&COUNTING, NULL));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_dice_core_init(&COUNTING, &no_cdi));
    TEST_ASSERT_EQUAL_UINT(0u, s_calls[OP_DERIVE]);
}

/* ---- the counting provider: every step is the provider's ------------------ */

static void test_each_operation_takes_exactly_its_provider_steps(void)
{
    uint8_t  buf[255];
    uint16_t t = 0u;
    uint8_t  g = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&COUNTING));
    TEST_ASSERT_EQUAL_UINT(2u, s_calls[OP_DERIVE]);
    TEST_ASSERT_EQUAL_UINT(0u, s_calls[OP_SHA] + s_calls[OP_PUBLIC] + s_calls[OP_SIGN]);
    /* The DeviceID key from the UDS, the alias key from the CDI. */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UDS, s_derived_from[TFW_DICE_KEY_DEVICEID], 32);
    TEST_ASSERT_EQUAL_UINT8(TFW_DEVICEID_LABEL_LEN, s_derived_label_len[TFW_DICE_KEY_DEVICEID]);
    TEST_ASSERT_EQUAL_MEMORY(TFW_DEVICEID_LABEL, s_derived_label[TFW_DICE_KEY_DEVICEID],
                             TFW_DEVICEID_LABEL_LEN);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(CDI, s_derived_from[TFW_DICE_KEY_ALIAS], 32);
    TEST_ASSERT_EQUAL_UINT8(TFW_DICE_ALIAS_LABEL_LEN, s_derived_label_len[TFW_DICE_KEY_ALIAS]);
    TEST_ASSERT_EQUAL_MEMORY(TFW_DICE_ALIAS_LABEL, s_derived_label[TFW_DICE_KEY_ALIAS],
                             TFW_DICE_ALIAS_LABEL_LEN);

    reset_counts();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_deviceid_pub(buf));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(buf));
    TEST_ASSERT_EQUAL_UINT(2u, s_calls[OP_PUBLIC]);
    TEST_ASSERT_EQUAL_UINT(0u, s_calls[OP_SHA] + s_calls[OP_DERIVE] + s_calls[OP_SIGN]);

    reset_counts();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_sign(DIGEST, buf));
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_SIGN]);
    TEST_ASSERT_EQUAL_UINT(0u, s_calls[OP_SHA] + s_calls[OP_DERIVE] + s_calls[OP_PUBLIC]);

    reset_counts();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_cert(NONCE, 0u, buf, 255u, &t, &g));
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_PUBLIC]);
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_SHA]);
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_SIGN]);
    TEST_ASSERT_EQUAL_UINT(0u, s_calls[OP_DERIVE]);
    TEST_ASSERT_EQUAL_UINT(0u, s_clears);
}

/* Runs one operation with step op refusing on its nth call. */
typedef tfw_status_t (*run_fn)(uint8_t *out);

static tfw_status_t run_init(uint8_t *out) { (void)out; return init_with(&COUNTING); }
static tfw_status_t run_deviceid(uint8_t *out) { return tfw_dice_core_deviceid_pub(out); }
static tfw_status_t run_alias_pub(uint8_t *out) { return tfw_dice_core_alias_pub(out); }
static tfw_status_t run_sign(uint8_t *out) { return tfw_dice_core_alias_sign(DIGEST, out); }
static tfw_status_t run_cert(uint8_t *out)
{
    uint16_t t = 0x1234u;
    uint8_t  g = 0x56u;
    tfw_status_t st = tfw_dice_core_alias_cert(NONCE, 0u, out, 255u, &t, &g);

    if (st != TFW_OK) {
        TEST_ASSERT_EQUAL_UINT16(0x1234u, t);
        TEST_ASSERT_EQUAL_UINT8(0x56u, g);
    }
    return st;
}

static void refuse_and_check(run_fn run, int op, unsigned nth)
{
    uint8_t buf[255];

    s_fail_op = -1;
    TEST_ASSERT_EQUAL(TFW_OK, init_with(&COUNTING));
    reset_counts();
    s_fail_op  = op;
    s_fail_nth = nth;
    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, run(buf));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
    /* The core cleared itself and the provider's keys. */
    TEST_ASSERT_TRUE(s_clears >= 1u);
    s_fail_op = -1;
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_deviceid_pub(buf));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_alias_sign(DIGEST, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_dice_crypto_soft.p256_public(TFW_DICE_KEY_DEVICEID, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_dice_crypto_soft.p256_public(TFW_DICE_KEY_ALIAS, buf));
}

static void test_every_provider_refusal_is_crypto_and_clears(void)
{
    refuse_and_check(run_init, OP_DERIVE, 1u);
    refuse_and_check(run_init, OP_DERIVE, 2u);
    refuse_and_check(run_deviceid, OP_PUBLIC, 1u);
    refuse_and_check(run_alias_pub, OP_PUBLIC, 1u);
    refuse_and_check(run_sign, OP_SIGN, 1u);
    refuse_and_check(run_cert, OP_PUBLIC, 1u);
    refuse_and_check(run_cert, OP_SHA, 1u);
    refuse_and_check(run_cert, OP_SIGN, 1u);
}

static void test_every_answer_comes_from_the_provider(void)
{
    uint8_t  dev[64], alias[64], sig[64], ref[64], seed[32];
    uint8_t  cert[640], digest[32], refcert[640];
    uint16_t n;

    s_mark = 1u;
    TEST_ASSERT_EQUAL(TFW_OK, init_with(&COUNTING));

    /* Each point is the provider's, marked: never one computed beside it. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_deviceid_pub(dev));
    for (uint8_t i = 0u; i < 64u; i++) { ref[i] = (uint8_t)(SEED_PUB[i] ^ 0x5Au); }
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, dev, 64);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(alias));
    seed_ref(CDI, TFW_DICE_ALIAS_LABEL, TFW_DICE_ALIAS_LABEL_LEN, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, ref));
    for (uint8_t i = 0u; i < 64u; i++) { ref[i] ^= 0x5Au; }
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, alias, 64);

    /* The signature is the provider's, over the caller's digest, alias key. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_sign(DIGEST, sig));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(DIGEST, s_signed[TFW_DICE_KEY_ALIAS], 32);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(s_sig_out[TFW_DICE_KEY_ALIAS], sig, 64);
    for (uint8_t i = 0u; i < 64u; i++) { sig[i] ^= 0xA5u; ref[i] ^= 0x5Au; }
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(ref, DIGEST, 32u, sig, uECC_secp256r1()));

    /* The DeviceID key signs the provider's hash of the TBS, which carries the
     * provider's alias point; the certificate carries the provider's signature. */
    n = core_cert(cert, sizeof cert, 255u);
    (void)reference_cert(alias, refcert, sizeof refcert, digest);
    for (uint8_t i = 0u; i < 32u; i++) { digest[i] ^= 0xFFu; }
    TEST_ASSERT_EQUAL_HEX8_ARRAY(digest, s_signed[TFW_DICE_KEY_DEVICEID], 32);
    TEST_ASSERT_TRUE(contains(cert, n, alias, 64u));
    /* s's DER INTEGER may drop leading zero bytes, never its last 31. */
    TEST_ASSERT_TRUE(contains(cert, n, &s_sig_out[TFW_DICE_KEY_DEVICEID][33], 31u));
}

/* --- #608 slice 2: the ATTEST frame and the CSR, built inside the core --- */

/* The frame the soft tier's ATTEST answers for NONCE's first 16 bytes, read
 * page by page off the wire handler. */
static void soft_attest(const uint8_t *nonce, uint8_t frame[TFW_ATTEST_LEN])
{
    uint8_t      out[TFW_MAX_PAYLOAD];
    uint8_t      page = 0u, got = 0u;
    tfw_reader_t r;
    tfw_writer_t w;

    tfw_attest_reset_state();
    tfw_reader_init(&r, nonce, TFW_ATTEST_NONCE_LEN);
    while (got < TFW_ATTEST_LEN) {
        uint8_t len;

        tfw_writer_init(&w, out, (uint8_t)sizeof out);
        TEST_ASSERT_EQUAL(TFW_OK, tfw_attest_cmd(&r, &w));
        TEST_ASSERT_EQUAL_UINT8(page, out[0]);
        TEST_ASSERT_EQUAL_UINT8(TFW_ATTEST_LEN, out[1]);
        len = (uint8_t)(tfw_writer_len(&w) - 2u);
        memcpy(&frame[got], &out[2], len);
        got = (uint8_t)(got + len);
        page++;
        tfw_reader_init(&r, &page, 1u);
    }
}

static void test_soft_attest_is_the_soft_tier_frame_signed_by_deviceid(void)
{
    uint8_t frame[TFW_ATTEST_LEN], ref[TFW_ATTEST_LEN], digest[32];

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&tfw_dice_crypto_soft));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_attest(NONCE, BOOT, UPTIME, frame));
    soft_attest(NONCE, ref);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, frame, TFW_ATTEST_LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_ALG_ECDSA_P256_SHA256_SOFT, frame[73]);
    tfw_sha256(frame, 73u, digest);
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(SEED_PUB, digest, 32u, &frame[74], uECC_secp256r1()));
}

static void test_attest_names_the_tier_and_signs_the_providers_hash(void)
{
    uint8_t frame[TFW_ATTEST_LEN], digest[32];
    tfw_dice_inputs_t in = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_SECURE_ELEMENT, 0u, NULL };

    s_mark = 1u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_init(&COUNTING, &in));
    reset_counts();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_attest(NONCE, BOOT, UPTIME, frame));
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_SHA]);
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_SIGN]);
    TEST_ASSERT_EQUAL_UINT(0u, s_calls[OP_DERIVE] + s_calls[OP_PUBLIC]);
    /* Not the software tier: the element's own ES256 AlgID. */
    TEST_ASSERT_EQUAL_HEX8(TFW_ALG_ECDSA_P256_SHA256, frame[73]);
    /* The DeviceID key signed the provider's (marked) hash of bytes 0..72,
     * and the frame carries the provider's signature. */
    tfw_sha256(frame, 73u, digest);
    for (uint8_t i = 0u; i < 32u; i++) { digest[i] ^= 0xFFu; }
    TEST_ASSERT_EQUAL_HEX8_ARRAY(digest, s_signed[TFW_DICE_KEY_DEVICEID], 32);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(s_sig_out[TFW_DICE_KEY_DEVICEID], &frame[74], 64);
    TEST_ASSERT_EACH_EQUAL_HEX8(0u, &frame[138], TFW_ATTEST_LEN - 138u);
}

static tfw_status_t run_attest(uint8_t *out) { return tfw_dice_core_attest(NONCE, BOOT, UPTIME, out); }

static void test_attest_refusals_clear_and_write_nothing(void)
{
    uint8_t buf[TFW_ATTEST_LEN];

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_attest(NONCE, BOOT, UPTIME, buf));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
    refuse_and_check(run_attest, OP_SHA, 1u);
    refuse_and_check(run_attest, OP_SIGN, 1u);
}

/* The CertificationRequestInfo csr.c emits for NONCE with subject pub. */
static uint16_t reference_cri(const uint8_t *nonce, const uint8_t pub[64], uint8_t *buf,
                              uint16_t cap)
{
    uint16_t off = 0u, total = 0u;
    uint8_t  got = 0u;
    tfw_alias_parts_t p = { nonce, UEID, FW_HASH, FW_HASH, NULL, NULL, pub, NULL, TFW_CRYPTO_SOFTWARE, NULL };

    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri(&p, off, buf + off, 200u, &total, &got));
        TEST_ASSERT_TRUE(total <= cap);
        off = (uint16_t)(off + got);
    } while (off < total);
    return total;
}

/* The request is the alias certificate's key asking for that key: its subject
 * is the certificate's, and the same key signs it. The DeviceID key, that
 * certificate's issuer, signs none of it. */
static void test_soft_csr_is_the_alias_keys_own_request(void)
{
    uint8_t  sig[64], ref[64], alias[64], seed[32], cert[640];
    uint8_t  cri[TFW_CSR_CRI_LEN], digest[32];
    uint16_t n;

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&tfw_dice_crypto_soft));
    seed_ref(CDI, TFW_DICE_ALIAS_LABEL, TFW_DICE_ALIAS_LABEL_LEN, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, alias));
    n = core_cert(cert, sizeof cert, 255u);
    TEST_ASSERT_TRUE(contains(cert, n, alias, 64u));

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_csr(NONCE, sig));
    n = reference_cri(NONCE, alias, cri, sizeof cri);
    TEST_ASSERT_TRUE(contains(cri, n, alias, 64u));
    tfw_sha256(cri, n, digest);
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(alias, digest, 32u, sig, uECC_secp256r1()));
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(SEED_PUB, digest, 32u, sig, uECC_secp256r1()));
    /* Deterministic ES256, so the answer is these 64 bytes and no others. */
    TEST_ASSERT_TRUE(tfw_deviceid_p256_sign(seed, digest, ref));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, sig, 64);

    /* Nor is it a request that names the DeviceID key as its subject. */
    n = reference_cri(NONCE, SEED_PUB, cri, sizeof cri);
    tfw_sha256(cri, n, digest);
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(SEED_PUB, digest, 32u, sig, uECC_secp256r1()));
}

static void test_csr_signs_the_providers_hash_of_the_cri(void)
{
    uint8_t  sig[64], pub[64], cri[TFW_CSR_CRI_LEN], digest[32];
    uint16_t n;

    s_mark = 1u;
    TEST_ASSERT_EQUAL(TFW_OK, init_with(&COUNTING));
    reset_counts();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_csr(NONCE, sig));
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_PUBLIC]);
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_SHA]);
    TEST_ASSERT_EQUAL_UINT(1u, s_calls[OP_SIGN]);
    TEST_ASSERT_EQUAL_UINT(0u, s_calls[OP_DERIVE]);
    /* The subject is the provider's (marked) alias point, the digest the
     * provider's (marked) hash, the answer the provider's signature. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(pub));
    n = reference_cri(NONCE, pub, cri, sizeof cri);
    tfw_sha256(cri, n, digest);
    for (uint8_t i = 0u; i < 32u; i++) { digest[i] ^= 0xFFu; }
    TEST_ASSERT_EQUAL_HEX8_ARRAY(digest, s_signed[TFW_DICE_KEY_ALIAS], 32);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(s_sig_out[TFW_DICE_KEY_ALIAS], sig, 64);
}

static tfw_status_t run_csr(uint8_t *out) { return tfw_dice_core_csr(NONCE, out); }

static void test_csr_refusals_clear_and_write_nothing(void)
{
    uint8_t buf[64];

    memset(buf, 0xEE, sizeof buf);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_dice_core_csr(NONCE, buf));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, buf, sizeof buf);
    refuse_and_check(run_csr, OP_PUBLIC, 1u);
    refuse_and_check(run_csr, OP_SHA, 1u);
    refuse_and_check(run_csr, OP_SIGN, 1u);
}

/* --- The signing rule: every exported operation, caller-chosen bytes in --- */

static tfw_status_t run_clear(uint8_t *out) { (void)out; tfw_dice_core_clear(); return TFW_OK; }
static tfw_status_t run_cert_chosen(uint8_t *out)
{
    uint16_t t = 0u;
    uint8_t  g = 0u;
    return tfw_dice_core_alias_cert(DIGEST, 0u, out, 255u, &t, &g);
}
static tfw_status_t run_attest_chosen(uint8_t *out) { return tfw_dice_core_attest(DIGEST, BOOT, UPTIME, out); }
static tfw_status_t run_csr_chosen(uint8_t *out) { return tfw_dice_core_csr(DIGEST, out); }

typedef struct {
    const char *name;
    run_fn      run;
    unsigned    deviceid_signs;
    uint16_t  (*want)(uint8_t *buf); /* what a DeviceID signature must be over */
} core_op_t;

/* The bytes a DeviceID-signing operation must hash for the caller's DIGEST:
 * the soft tier's own structures for the same inputs. buf holds 512 bytes. */
#define ATTEST_SIGNED_LEN 73u /* the frame before its AlgID */

static uint16_t want_tbs(uint8_t *buf)
{
    uint8_t  pub[64], sig[64], cert[1024], digest[32], h[32], got = 0u;
    uint16_t total = 0u, off = 0u, n;
    tfw_alias_parts_t p = { DIGEST, UEID, FW_HASH, FW_HASH, NULL, NULL, pub, sig, TFW_CRYPTO_SOFTWARE, NULL };

    TEST_ASSERT_EQUAL(TFW_OK, COUNTING.p256_public(TFW_DICE_KEY_ALIAS, pub));
    memset(sig, 0, sizeof sig);
    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_cert(&p, off, cert + off, 200u, &total, &got));
        TEST_ASSERT_TRUE(total <= sizeof cert);
        off = (uint16_t)(off + got);
    } while (off < total);
    /* The certificate's first element, after its own SEQUENCE header, is the
     * TBSCertificate: a SEQUENCE with two length bytes. */
    TEST_ASSERT_EQUAL_HEX8(0x30u, cert[4]);
    TEST_ASSERT_EQUAL_HEX8(0x82u, cert[5]);
    n = (uint16_t)(4u + (((uint32_t)cert[6] << 8) | cert[7]));
    TEST_ASSERT_TRUE(n <= 512u && 4u + n <= total);
    memcpy(buf, cert + 4, n);
    /* ... and it is the TBS whose digest the soft tier signs. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_alias_tbs_digest(&p, digest));
    tfw_sha256(buf, n, h);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(digest, h, 32);
    return n;
}

static uint16_t want_frame(uint8_t *buf)
{
    soft_attest(DIGEST, buf);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UEID, &buf[17], sizeof UEID);
    return ATTEST_SIGNED_LEN;
}

/* Every tfw_dice_core_* in dice_core.h; a new one joins this list. The
 * caller's bytes are DIGEST wherever the operation takes any. */
static const core_op_t OPS[] = {
    { "init",         run_init,          0u, NULL       },
    { "deviceid_pub", run_deviceid,      0u, NULL       },
    { "alias_pub",    run_alias_pub,     0u, NULL       },
    /* The one operation that signs the caller's digest: with the alias key. */
    { "alias_sign",   run_sign,          0u, NULL       },
    { "alias_cert",   run_cert_chosen,   1u, want_tbs   },
    { "attest",       run_attest_chosen, 1u, want_frame },
    /* The certification request is the alias key's. */
    { "csr",          run_csr_chosen,    0u, NULL       },
    { "clear",        run_clear,         0u, NULL       },
};

static void test_no_operation_signs_caller_chosen_bytes_with_deviceid(void)
{
    uint8_t buf[255];
    uint8_t want[512];

    for (size_t i = 0u; i < sizeof OPS / sizeof OPS[0]; i++) {
        if (OPS[i].run != run_init) {
            TEST_ASSERT_EQUAL(TFW_OK, init_with(&COUNTING));
        }
        s_want_in     = NULL;
        s_want_in_len = 0u;
        if (OPS[i].want != NULL) {
            s_want_in_len = OPS[i].want(want);
            s_want_in     = want;
        }
        memset(s_signed, 0, sizeof s_signed);
        memset(s_last_hash, 0, sizeof s_last_hash);
        memset(s_last_in, 0, sizeof s_last_in);
        s_last_in_len = 0u;
        s_dev_signs = 0u;
        s_dev_unbound = 0u;
        TEST_ASSERT_EQUAL_MESSAGE(TFW_OK, OPS[i].run(buf), OPS[i].name);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(OPS[i].deviceid_signs, s_dev_signs, OPS[i].name);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0u, s_dev_unbound, OPS[i].name);
        if (OPS[i].run == run_sign) {
            TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(DIGEST, s_signed[TFW_DICE_KEY_ALIAS], 32,
                                                 OPS[i].name);
        }
    }
    s_want_in = NULL;
}

/* The guard above bites: the provider's hash, just taken, of the caller's
 * digest, or the caller's digest itself, signed by the DeviceID key while
 * the core is building the alias certificate, is counted unbound; the hash of
 * the TBS the core must build is not. */
static void test_the_signing_guard_counts_a_hash_of_caller_bytes(void)
{
    uint8_t want[512], h[32], sig[64];

    TEST_ASSERT_EQUAL(TFW_OK, init_with(&COUNTING));
    s_want_in_len = want_tbs(want);
    s_want_in     = want;
    s_dev_signs   = 0u;
    s_dev_unbound = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, COUNTING.sha256(DIGEST, 32u, h));
    TEST_ASSERT_EQUAL(TFW_OK, COUNTING.p256_sign(TFW_DICE_KEY_DEVICEID, h, sig));
    TEST_ASSERT_EQUAL_UINT(1u, s_dev_unbound);

    TEST_ASSERT_EQUAL(TFW_OK, COUNTING.p256_sign(TFW_DICE_KEY_DEVICEID, DIGEST, sig));
    TEST_ASSERT_EQUAL_UINT(2u, s_dev_unbound);

    TEST_ASSERT_EQUAL(TFW_OK, COUNTING.sha256(want, s_want_in_len, h));
    TEST_ASSERT_EQUAL(TFW_OK, COUNTING.p256_sign(TFW_DICE_KEY_DEVICEID, h, sig));
    TEST_ASSERT_EQUAL_UINT(2u, s_dev_unbound);
    TEST_ASSERT_EQUAL_UINT(3u, s_dev_signs);
    s_want_in = NULL;
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_soft_deviceid_pub_is_the_pinned_point);
    RUN_TEST(test_soft_alias_pub_is_the_cdi_derived_key);
    RUN_TEST(test_soft_alias_cert_is_the_reference_chain);
    RUN_TEST(test_alias_cert_never_writes_past_one_full_page);
    RUN_TEST(test_dev_inputs_keep_not_secure_on_the_trustzone_tier);
    RUN_TEST(test_soft_alias_sign_verifies_under_the_alias_pub_only);
    RUN_TEST(test_before_init_and_after_clear_is_not_provisioned);
    RUN_TEST(test_a_null_provider_or_input_is_refused);
    RUN_TEST(test_each_operation_takes_exactly_its_provider_steps);
    RUN_TEST(test_every_provider_refusal_is_crypto_and_clears);
    RUN_TEST(test_every_answer_comes_from_the_provider);
    RUN_TEST(test_soft_attest_is_the_soft_tier_frame_signed_by_deviceid);
    RUN_TEST(test_attest_names_the_tier_and_signs_the_providers_hash);
    RUN_TEST(test_attest_refusals_clear_and_write_nothing);
    RUN_TEST(test_soft_csr_is_the_alias_keys_own_request);
    RUN_TEST(test_csr_signs_the_providers_hash_of_the_cri);
    RUN_TEST(test_csr_refusals_clear_and_write_nothing);
    RUN_TEST(test_no_operation_signs_caller_chosen_bytes_with_deviceid);
    RUN_TEST(test_the_signing_guard_counts_a_hash_of_caller_bytes);
    return UNITY_END();
}
