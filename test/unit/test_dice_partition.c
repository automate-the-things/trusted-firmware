/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's PSA service (#608 slice 4) on host, through the PSA
 * service fake (test/mock/psa/service.h): each message goes in as a client's
 * psa_call would hand it over, tfw_dice_partition_serve takes it with
 * psa_get and answers it with psa_reply, and the fake records every byte the
 * partition writes.
 *
 * Each message type answers what the DICE core (over the soft provider)
 * answers for the same input. A wrong in-vector count or size, or an
 * out-vector past the listed ones, is refused with nothing written; an
 * out-vector too small is refused with nothing written; every other type
 * value is refused with nothing written (the plan's signing-oracle guard).
 */
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "uECC.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "sha256.h"
#include "deviceid_p256.h"
#include "psa/service.h"
#include "tfw/dice_psa.h"
#include "../../src/caps/alias.h"
#include "../../src/caps/csr.h"
#include "../../src/core/app_runner.h"
#include "../../src/core/handoff.h"
#include "../../src/core/platform_id.h"
#include "../../src/tz/dice_core.h"
#include "../../src/tz/dice_crypto.h"
#include "../../src/tz/tfm/dice_partition.h"

static uint8_t UDS[32];
static uint8_t CDI[32];
static uint8_t UEID[TFW_ATTEST_ID_LEN];
static uint8_t FW_HASH[32];
static uint8_t NONCE[32];
static uint8_t DIGEST[32];

#define BOOT   0x01020304u
#define UPTIME 0x0A0B0C0Du

/* ---- the partition's own counter and clock --------------------------------- */

uint32_t tfw_dice_partition_boot(void) { return BOOT; }
uint32_t tfw_dice_partition_uptime_ms(void) { return UPTIME; }

/* The partition's init status, as each case sets it (setUp: no inputs). */
static tfw_status_t s_init_status;
tfw_status_t tfw_dice_partition_init_status(void) { return s_init_status; }

/* ---- alias.c's, attest.c's and csr.c's environment: not reached ------------- */

tfw_status_t tfw_crypto_pubkey(uint8_t out[64])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}
tfw_status_t tfw_crypto_sign(const uint8_t digest[32], uint8_t sig[64], uint8_t *alg)
{
    (void)digest;
    (void)sig;
    (void)alg;
    return TFW_ERR_UNSUPPORTED;
}
tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}
tfw_status_t tfw_crypto_counter(uint8_t idx, uint32_t *out)
{
    (void)idx;
    *out = 0u;
    return TFW_OK;
}
tfw_ms_t tfw_hal_millis(void) { return 0u; }
tfw_crypto_tier_t tfw_crypto_tier(void) { return TFW_CRYPTO_SOFTWARE; }
const uint8_t *tfw_platform_id_serial(void) { return UEID; }
const uint8_t *tfw_boot_handoff_measurement(void) { return FW_HASH; }
const uint8_t *tfw_boot_handoff_fw_hash(void) { return FW_HASH; }
tfw_status_t tfw_app_runner_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

/* ---- helpers ---------------------------------------------------------------- */

static void init_core(void)
{
    tfw_dice_inputs_t in = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, NULL };

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_init(&tfw_dice_crypto_soft, &in));
}

/* A well-formed message of each type, its vectors at the listed sizes. */
static uint8_t s_cert_win[TFW_DICE_PSA_ALIAS_CERT_IN1];

static psa_fake_msg_t good(int32_t type)
{
    psa_fake_msg_t m;

    memset(&m, 0, sizeof m);
    m.type = type;
    switch (type) {
    case TFW_DICE_PSA_DEVICEID_PUB:
        m.out_size[0] = TFW_DICE_PSA_DEVICEID_PUB_OUT0;
        break;
    case TFW_DICE_PSA_ALIAS_PUB:
        m.out_size[0] = TFW_DICE_PSA_ALIAS_PUB_OUT0;
        break;
    case TFW_DICE_PSA_ALIAS_SIGN:
        m.in[0]       = DIGEST;
        m.in_size[0]  = TFW_DICE_PSA_ALIAS_SIGN_IN0;
        m.out_size[0] = TFW_DICE_PSA_ALIAS_SIGN_OUT0;
        break;
    case TFW_DICE_PSA_ALIAS_CERT:
        m.in[0]       = NONCE;
        m.in_size[0]  = TFW_DICE_PSA_ALIAS_CERT_IN0;
        m.in[1]       = s_cert_win;
        m.in_size[1]  = TFW_DICE_PSA_ALIAS_CERT_IN1;
        m.out_size[0] = TFW_DICE_PSA_ALIAS_CERT_OUT0;
        m.out_size[1] = s_cert_win[2];
        break;
    case TFW_DICE_PSA_ATTEST:
        m.in[0]       = NONCE;
        m.in_size[0]  = TFW_DICE_PSA_ATTEST_IN0;
        m.out_size[0] = TFW_DICE_PSA_ATTEST_OUT0;
        break;
    case TFW_DICE_PSA_CSR:
        m.in[0]       = NONCE;
        m.in_size[0]  = TFW_DICE_PSA_CSR_IN0;
        m.out_size[0] = TFW_DICE_PSA_CSR_OUT0;
        break;
    default:
        TEST_FAIL_MESSAGE("no such type");
    }
    return m;
}

static const int32_t TYPES[] = {
    TFW_DICE_PSA_DEVICEID_PUB, TFW_DICE_PSA_ALIAS_PUB, TFW_DICE_PSA_ALIAS_SIGN,
    TFW_DICE_PSA_ALIAS_CERT,   TFW_DICE_PSA_ATTEST,    TFW_DICE_PSA_CSR,
};
#define N_TYPES (sizeof TYPES / sizeof TYPES[0])

/* Posts m, serves it once, and returns the one reply's status. */
static psa_status_t call(const psa_fake_msg_t *m)
{
    psa_status_t st = 0x7777;

    psa_fake_post(m);
    tfw_dice_partition_serve(1u);
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_replies(&st));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_violations());
    return st;
}

static void refused(const psa_fake_msg_t *m, psa_status_t want)
{
    char what[48];

    snprintf(what, sizeof what, "type %ld", (long)m->type);
    TEST_ASSERT_EQUAL_INT_MESSAGE(want, call(m), what);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0u, psa_fake_writes(), what);
}

static void written(uint32_t idx, const uint8_t *want, size_t n)
{
    size_t         len;
    const uint8_t *w = psa_fake_written(idx, &len);

    TEST_ASSERT_EQUAL_UINT(n, len);
    TEST_ASSERT_EQUAL_MEMORY(want, w, n);
}

void setUp(void)
{
    size_t i;

    for (i = 0u; i < 32u; i++) {
        UDS[i]     = (uint8_t)i;
        CDI[i]     = (uint8_t)(0x40u + i);
        FW_HASH[i] = (uint8_t)(0x80u + i);
        NONCE[i]   = (uint8_t)(0xA0u + i);
        DIGEST[i]  = (uint8_t)(0xC0u + i);
    }
    for (i = 0u; i < TFW_ATTEST_ID_LEN; i++) {
        UEID[i] = (uint8_t)(0x10u + i);
    }
    s_cert_win[0] = 0u;
    s_cert_win[1] = 0u;
    s_cert_win[2] = TFW_DICE_PSA_PAGE_MAX;
    psa_fake_service_reset();
    tfw_dice_core_clear();
    s_init_status = TFW_ERR_NOT_PROVISIONED;
}
void tearDown(void) { tfw_dice_core_clear(); }

/* ---- the shared header ------------------------------------------------------ */

/* The header the non-secure client includes holds plain numbers; they are the
 * core's sizes. */
void test_header_sizes_are_the_cores(void)
{
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_KEY_LEN, TFW_DICE_PSA_DEVICEID_PUB_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_KEY_LEN, TFW_DICE_PSA_ALIAS_PUB_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_DIGEST_LEN, TFW_DICE_PSA_ALIAS_SIGN_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_SIG_LEN, TFW_DICE_PSA_ALIAS_SIGN_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_NONCE_LEN, TFW_DICE_PSA_ALIAS_CERT_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_PAGE_MAX, TFW_DICE_PSA_PAGE_MAX);
    TEST_ASSERT_EQUAL_UINT(TFW_ATTEST_NONCE_LEN, TFW_DICE_PSA_ATTEST_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_ATTEST_LEN, TFW_DICE_PSA_ATTEST_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_NONCE_LEN, TFW_DICE_PSA_CSR_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_SIG_LEN, TFW_DICE_PSA_CSR_OUT0);
}

/* ---- the fake itself -------------------------------------------------------- */

void test_fake_hands_over_one_message_and_records_writes_and_reply(void)
{
    static const uint8_t in0[3] = { 1u, 2u, 3u };
    psa_fake_msg_t m;
    psa_msg_t      msg;
    uint8_t        buf[8];
    psa_status_t   st;

    memset(&m, 0, sizeof m);
    m.type        = 7;
    m.in[0]       = in0;
    m.in_size[0]  = sizeof in0;
    m.out_size[1] = 4u;
    psa_fake_post(&m);

    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, psa_get(1u, &msg));
    TEST_ASSERT_EQUAL_INT(7, msg.type);
    TEST_ASSERT_EQUAL_UINT(3u, msg.in_size[0]);
    TEST_ASSERT_EQUAL_UINT(4u, msg.out_size[1]);
    TEST_ASSERT_EQUAL_UINT(2u, psa_read(msg.handle, 0u, buf, 2u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_read(msg.handle, 0u, buf + 2, 8u));
    TEST_ASSERT_EQUAL_MEMORY(in0, buf, 3u);
    psa_write(msg.handle, 1u, in0, 3u);
    psa_reply(msg.handle, PSA_ERROR_NOT_SUPPORTED);

    written(1u, in0, 3u);
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_replies(&st));
    TEST_ASSERT_EQUAL_INT(PSA_ERROR_NOT_SUPPORTED, st);
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_violations());
}

void test_fake_counts_what_tfm_would_panic_on(void)
{
    psa_fake_msg_t m;
    psa_msg_t      msg;
    psa_status_t   st;
    uint8_t        buf[8] = { 0 };

    TEST_ASSERT_EQUAL_INT(PSA_ERROR_DOES_NOT_EXIST, psa_get(1u, &msg));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_violations());

    memset(&m, 0, sizeof m);
    m.out_size[0] = 2u;
    psa_fake_post(&m);
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, psa_get(1u, &msg));
    psa_write(msg.handle, 0u, buf, 3u);            /* past the vector */
    psa_write(msg.handle, PSA_MAX_IOVEC, buf, 1u); /* no such vector */
    psa_reply(msg.handle, PSA_SUCCESS);
    psa_reply(msg.handle, PSA_SUCCESS);            /* a second reply */
    TEST_ASSERT_EQUAL_UINT(3u, psa_fake_violations());
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_replies(&st));
}

/* ---- each message type answers what the core answers ----------------------- */

void test_deviceid_pub_is_the_cores(void)
{
    psa_fake_msg_t m = good(TFW_DICE_PSA_DEVICEID_PUB);
    uint8_t        want[TFW_DICE_KEY_LEN];

    init_core();
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_deviceid_pub(want));
    written(0u, want, sizeof want);
}

void test_alias_pub_is_the_cores(void)
{
    psa_fake_msg_t m = good(TFW_DICE_PSA_ALIAS_PUB);
    uint8_t        want[TFW_DICE_KEY_LEN];

    init_core();
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(want));
    written(0u, want, sizeof want);
}

void test_alias_sign_is_the_cores_and_verifies_under_the_alias_key(void)
{
    psa_fake_msg_t m = good(TFW_DICE_PSA_ALIAS_SIGN);
    uint8_t        want[TFW_DICE_SIG_LEN];
    uint8_t        pub[TFW_DICE_KEY_LEN];
    size_t         len;
    const uint8_t *sig;

    init_core();
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_sign(DIGEST, want));
    written(0u, want, sizeof want);
    sig = psa_fake_written(0u, &len);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(pub));
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, DIGEST, 32u, sig, uECC_secp256r1()));
}

/* Two windows: the first page whole, and one from an odd offset with an odd
 * cap into a larger out-vector. */
void test_alias_cert_pages_are_the_cores(void)
{
    static const struct { uint16_t off; uint8_t cap; size_t out1; } W[] = {
        { 0u, 255u, 255u }, { 257u, 37u, 300u },
    };
    size_t i;

    init_core();
    for (i = 0u; i < sizeof W / sizeof W[0]; i++) {
        uint8_t        page[TFW_DICE_PAGE_MAX];
        uint8_t        head[TFW_DICE_PSA_ALIAS_CERT_OUT0];
        uint16_t       total = 0u;
        uint8_t        got   = 0u;
        psa_fake_msg_t m;

        s_cert_win[0] = (uint8_t)(W[i].off & 0xFFu);
        s_cert_win[1] = (uint8_t)(W[i].off >> 8);
        s_cert_win[2] = W[i].cap;
        m             = good(TFW_DICE_PSA_ALIAS_CERT);
        m.out_size[1] = W[i].out1;
        TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_cert(NONCE, W[i].off, page,
                                                           W[i].cap, &total, &got));
        TEST_ASSERT_EQUAL_UINT(W[i].cap, got);
        head[0] = (uint8_t)(total & 0xFFu);
        head[1] = (uint8_t)(total >> 8);
        head[2] = got;
        written(0u, head, sizeof head);
        written(1u, page, got);
    }
}

void test_alias_cert_past_the_end_is_the_cores_refusal(void)
{
    psa_fake_msg_t m;

    init_core();
    s_cert_win[0] = 0xFFu;
    s_cert_win[1] = 0xFFu;
    m             = good(TFW_DICE_PSA_ALIAS_CERT);
    refused(&m, (psa_status_t)TFW_ERR_RANGE);
}

/* boot and uptime are the partition's own (tfw_dice_partition_boot and
 * _uptime_ms), never the caller's. */
void test_attest_is_the_cores_with_the_partitions_counter_and_clock(void)
{
    psa_fake_msg_t m = good(TFW_DICE_PSA_ATTEST);
    uint8_t        want[TFW_ATTEST_LEN];

    init_core();
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_attest(NONCE, BOOT, UPTIME, want));
    written(0u, want, sizeof want);
}

/* The request's signature leaves the partition under the alias key it answers
 * for ALIAS_PUB, never under the DeviceID key (#608 slice 9g). */
void test_csr_verifies_under_the_alias_key_only(void)
{
    psa_fake_msg_t    m = good(TFW_DICE_PSA_CSR);
    uint8_t           alias[TFW_DICE_KEY_LEN], deviceid[TFW_DICE_KEY_LEN];
    uint8_t           digest[TFW_SHA256_LEN];
    const uint8_t    *sig;
    size_t            len;
    tfw_alias_parts_t p = { NONCE, UEID, FW_HASH, FW_HASH, NULL, NULL, alias, NULL, TFW_CRYPTO_SOFTWARE, NULL };

    init_core();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_pub(alias));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_deviceid_pub(deviceid));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_csr_cri_digest(&p, digest));
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
    sig = psa_fake_written(0u, &len);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_SIG_LEN, len);
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(alias, digest, sizeof digest, sig, uECC_secp256r1()));
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(deviceid, digest, sizeof digest, sig, uECC_secp256r1()));
}

void test_csr_is_the_cores(void)
{
    psa_fake_msg_t m = good(TFW_DICE_PSA_CSR);
    uint8_t        want[TFW_DICE_SIG_LEN];

    init_core();
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_csr(NONCE, want));
    written(0u, want, sizeof want);
}

/* A larger out-vector than listed is accepted; the answer's length is the
 * listed one. */
void test_a_larger_out_vector_takes_the_listed_length(void)
{
    psa_fake_msg_t m = good(TFW_DICE_PSA_CSR);
    uint8_t        want[TFW_DICE_SIG_LEN];

    init_core();
    m.out_size[0] = PSA_FAKE_OUT_MAX;
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, call(&m));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_csr(NONCE, want));
    written(0u, want, sizeof want);
}

/* The core's refusal is the reply, with nothing written. */
void test_before_init_every_type_is_not_provisioned_and_writes_nothing(void)
{
    size_t i;

    for (i = 0u; i < N_TYPES; i++) {
        psa_fake_msg_t m = good(TYPES[i]);

        refused(&m, (psa_status_t)TFW_ERR_NOT_PROVISIONED);
    }
}

/* review F2: a failed init is TFW_ERR_CRYPTO, not an unprovisioned device;
 * an init that succeeded and a partition with no inputs stay not provisioned
 * when the core is uninitialised. */
void test_a_failed_init_answers_crypto_and_writes_nothing(void)
{
    static const tfw_status_t KEEP[] = { TFW_OK, TFW_ERR_NOT_PROVISIONED };
    size_t i;
    size_t k;

    s_init_status = TFW_ERR_CRYPTO;
    for (i = 0u; i < N_TYPES; i++) {
        psa_fake_msg_t m = good(TYPES[i]);

        refused(&m, (psa_status_t)TFW_ERR_CRYPTO);
    }
    s_init_status = TFW_ERR_RANGE;
    {
        psa_fake_msg_t m = good(TYPES[0]);

        refused(&m, (psa_status_t)TFW_ERR_CRYPTO);
    }
    for (k = 0u; k < sizeof KEEP / sizeof KEEP[0]; k++) {
        psa_fake_msg_t m = good(TYPES[0]);

        s_init_status = KEEP[k];
        refused(&m, (psa_status_t)TFW_ERR_NOT_PROVISIONED);
    }
}

/* A failed init does not hide the shape refusals before the core is asked. */
void test_a_failed_init_leaves_a_shape_refusal_alone(void)
{
    psa_fake_msg_t m = good(TFW_DICE_PSA_DEVICEID_PUB);

    s_init_status = TFW_ERR_CRYPTO;
    m.type = -1;
    refused(&m, PSA_ERROR_NOT_SUPPORTED);
}

/* ---- refusals: nothing written --------------------------------------------- */

void test_a_wrong_in_vector_size_is_refused(void)
{
    size_t i;
    int    d;

    init_core();
    for (i = 0u; i < N_TYPES; i++) {
        uint32_t v;

        for (v = 0u; v < PSA_MAX_IOVEC; v++) {
            for (d = -1; d <= 1; d += 2) {
                psa_fake_msg_t m = good(TYPES[i]);

                if (m.in_size[v] == 0u && d < 0) {
                    continue;
                }
                m.in[v]      = m.in[v] != NULL ? m.in[v] : NONCE;
                m.in_size[v] = (size_t)((long)m.in_size[v] + d);
                refused(&m, PSA_ERROR_INVALID_ARGUMENT);
            }
        }
    }
}

/* A listed in-vector left out, or an out-vector past the listed ones. */
void test_a_wrong_vector_count_is_refused(void)
{
    size_t i;

    init_core();
    for (i = 0u; i < N_TYPES; i++) {
        psa_fake_msg_t base = good(TYPES[i]);
        uint32_t       v;

        for (v = 0u; v < PSA_MAX_IOVEC; v++) {
            psa_fake_msg_t m = base;

            if (m.in_size[v] != 0u) {
                m.in_size[v] = 0u;
                refused(&m, PSA_ERROR_INVALID_ARGUMENT);
            }
            m = base;
            if (m.out_size[v] == 0u &&
                !(TYPES[i] == TFW_DICE_PSA_ALIAS_CERT && v == 1u)) {
                m.out_size[v] = 1u;
                refused(&m, PSA_ERROR_INVALID_ARGUMENT);
            }
        }
    }
}

void test_an_out_vector_too_small_is_refused(void)
{
    size_t i;

    init_core();
    for (i = 0u; i < N_TYPES; i++) {
        psa_fake_msg_t m = good(TYPES[i]);

        m.out_size[0]--;
        refused(&m, PSA_ERROR_BUFFER_TOO_SMALL);
    }
}

void test_an_alias_cert_page_smaller_than_its_cap_is_refused(void)
{
    psa_fake_msg_t m;

    init_core();
    s_cert_win[2] = 40u;
    m             = good(TFW_DICE_PSA_ALIAS_CERT);
    m.out_size[1] = 39u;
    refused(&m, PSA_ERROR_BUFFER_TOO_SMALL);
    m.out_size[1] = 0u;
    refused(&m, PSA_ERROR_BUFFER_TOO_SMALL);
}

/* Every type value not in dice_psa.h, with vectors any listed type would
 * take, is refused: no unlisted type reaches the core. */
void test_every_other_type_is_refused(void)
{
    static const int32_t EDGES[] = { INT32_MIN, INT32_MIN + 1, -2, -1, 0,
                                     INT32_MAX - 1, INT32_MAX };
    size_t   i;
    int32_t  t;

    init_core();
    for (i = 0u; i < sizeof EDGES / sizeof EDGES[0]; i++) {
        size_t k;

        for (k = 0u; k < N_TYPES; k++) {
            psa_fake_msg_t m = good(TYPES[k]);

            m.type = EDGES[i];
            refused(&m, PSA_ERROR_NOT_SUPPORTED);
        }
    }
    for (t = TFW_DICE_PSA_CSR + 1; t <= 0x1000; t++) {
        psa_fake_msg_t m = good(TFW_DICE_PSA_ATTEST);

        m.type = t;
        refused(&m, PSA_ERROR_NOT_SUPPORTED);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_header_sizes_are_the_cores);
    RUN_TEST(test_fake_hands_over_one_message_and_records_writes_and_reply);
    RUN_TEST(test_fake_counts_what_tfm_would_panic_on);
    RUN_TEST(test_deviceid_pub_is_the_cores);
    RUN_TEST(test_alias_pub_is_the_cores);
    RUN_TEST(test_alias_sign_is_the_cores_and_verifies_under_the_alias_key);
    RUN_TEST(test_alias_cert_pages_are_the_cores);
    RUN_TEST(test_alias_cert_past_the_end_is_the_cores_refusal);
    RUN_TEST(test_attest_is_the_cores_with_the_partitions_counter_and_clock);
    RUN_TEST(test_csr_verifies_under_the_alias_key_only);
    RUN_TEST(test_csr_is_the_cores);
    RUN_TEST(test_a_larger_out_vector_takes_the_listed_length);
    RUN_TEST(test_before_init_every_type_is_not_provisioned_and_writes_nothing);
    RUN_TEST(test_a_failed_init_answers_crypto_and_writes_nothing);
    RUN_TEST(test_a_failed_init_leaves_a_shape_refusal_alone);
    RUN_TEST(test_a_wrong_in_vector_size_is_refused);
    RUN_TEST(test_a_wrong_vector_count_is_refused);
    RUN_TEST(test_an_out_vector_too_small_is_refused);
    RUN_TEST(test_an_alias_cert_page_smaller_than_its_cap_is_refused);
    RUN_TEST(test_every_other_type_is_refused);
    return UNITY_END();
}
