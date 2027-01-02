/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw_hsslms_verify (src/crypto/hsslms.c) on the test cases of RFC 8554
 * Appendix F and on trees of height 10 and 20, whose making
 * testdata/hsslms_vectors.h gives. Every refusal changes one thing of a
 * genuine case. A shortened signature is an allocation of its own length, so
 * the address sanitizer sees a read past it.
 *
 * tfw_crypto_sha256 is this file's, over the tree's SHA-256. It counts, so a
 * test can tell a refusal made before any hashing from one the hashes made.
 */
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "tfw/crypto.h"
#include "hsslms.h"
#include "sha256.h"
#include "hsslms_vectors.h"

/* Offsets in the HSS public key. */
#define PUB_LEVELS   0u
#define PUB_LMS      4u
#define PUB_OTS      8u
#define PUB_I        12u
#define PUB_K        28u

/* Offsets in a signature: the first level's, then the second's of Test Case 1. */
#define SIG_NSPK     0u
#define SIG_Q        4u
#define SIG_OTS      8u
#define SIG_LMS      1132u
#define SIG_CHILD    1296u /* the second level's public key, 56 bytes */
#define SIG_SECOND   1352u /* its signature: q first */

#define LMS_H5       5u
#define LMS_H10      6u
#define LMS_H25      9u
#define H10_LEAVES   1024u
#define OTS_W4       3u
#define OTS_W8       4u
#define ERASED       0xFFFFFFFFu

static uint8_t      pub[sizeof HSSLMS_TC1_PUB];
static uint8_t      sig[sizeof HSSLMS_TC1_SIG + 1u];
static uint8_t      msg[TFW_HSSLMS_MSG_MAX + 1u];
static uint32_t     hashes;
static uint32_t     hash_fails_at; /* the call that fails, from 1; 0: none */

tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    hashes++;
    tfw_sha256(data, len, out);
    return hashes == hash_fails_at ? TFW_ERR_TIMEOUT : TFW_OK;
}

static void put32(uint8_t *at, uint32_t v)
{
    at[0] = (uint8_t)(v >> 24);
    at[1] = (uint8_t)(v >> 16);
    at[2] = (uint8_t)(v >> 8);
    at[3] = (uint8_t)v;
}

void setUp(void)
{
    memcpy(pub, HSSLMS_TC1_PUB, sizeof pub);
    memset(sig, 0, sizeof sig);
    memcpy(sig, HSSLMS_TC1_SIG, sizeof HSSLMS_TC1_SIG);
    memset(msg, 0, sizeof msg);
    memcpy(msg, HSSLMS_TC1_MSG, sizeof HSSLMS_TC1_MSG);
    hash_fails_at = 0u;
}

void tearDown(void) {}

static tfw_status_t verify_len(uint16_t sig_len)
{
    hashes = 0u;
    return tfw_hsslms_verify(pub, sizeof pub, msg, sizeof HSSLMS_TC1_MSG, sig, sig_len);
}

static tfw_status_t verify(void)
{
    return verify_len(sizeof HSSLMS_TC1_SIG);
}

static void refused_before_hashing(tfw_status_t want)
{
    TEST_ASSERT_EQUAL(want, verify());
    TEST_ASSERT_EQUAL_UINT32(0u, hashes);
}

static void test_rfc8554_test_case_1_verifies(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, verify());
}

/* The second level of Test Case 1 is a tree of its own: under an HSS key of one
 * level it is the signature of the same message. Returns its length. */
static uint16_t single_tree(void)
{
    uint16_t len = (uint16_t)(sizeof HSSLMS_TC1_SIG - SIG_SECOND);

    put32(&pub[PUB_LEVELS], 1u);
    memcpy(&pub[PUB_LMS], &HSSLMS_TC1_SIG[SIG_CHILD], sizeof pub - PUB_LMS);
    put32(&sig[SIG_NSPK], 0u);
    memcpy(&sig[SIG_Q], &HSSLMS_TC1_SIG[SIG_SECOND], len);
    return (uint16_t)(SIG_Q + len);
}

static void test_a_single_tree_verifies(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, verify_len(single_tree()));
}

/* The parameter set the hybrid boards sign with: one tree of height 20, whose
 * signature is 1776 bytes and whose leaf number is past 16 bits. */
static void test_a_tree_of_height_20_verifies(void)
{
    uint8_t changed[sizeof HSSLMS_H20_SIG];

    TEST_ASSERT_EQUAL_UINT16(1776u, sizeof HSSLMS_H20_SIG);
    TEST_ASSERT_EQUAL(TFW_OK,
                      tfw_hsslms_verify(HSSLMS_H20_PUB, sizeof HSSLMS_H20_PUB,
                                        HSSLMS_H20_MSG, sizeof HSSLMS_H20_MSG,
                                        HSSLMS_H20_SIG, sizeof HSSLMS_H20_SIG));

    /* The last byte is the top node of the path. */
    memcpy(changed, HSSLMS_H20_SIG, sizeof changed);
    changed[sizeof changed - 1u] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      tfw_hsslms_verify(HSSLMS_H20_PUB, sizeof HSSLMS_H20_PUB,
                                        HSSLMS_H20_MSG, sizeof HSSLMS_H20_MSG,
                                        changed, sizeof changed));
}

/* One level of height 10, whose vector says how its key was made. */
static tfw_status_t verify_h10(const uint8_t *at, uint16_t len)
{
    hashes = 0u;
    return tfw_hsslms_verify(HSSLMS_H10_PUB, sizeof HSSLMS_H10_PUB,
                             HSSLMS_H10_MSG, sizeof HSSLMS_H10_MSG, at, len);
}

static void test_a_tree_of_height_10_verifies(void)
{
    uint8_t changed[sizeof HSSLMS_H10_SIG];
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_OK, verify_h10(HSSLMS_H10_SIG, sizeof HSSLMS_H10_SIG));

    /* The last byte of the last node of the path, then its first. */
    memcpy(changed, HSSLMS_H10_SIG, sizeof changed);
    for (i = 1u; i <= TFW_SHA256_LEN; i = (uint8_t)(i + TFW_SHA256_LEN - 1u)) {
        changed[sizeof changed - i] ^= 0x01u;
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_h10(changed, sizeof changed));
        changed[sizeof changed - i] ^= 0x01u;
    }
}

static void test_a_leaf_number_past_a_tree_of_height_10_is_refused(void)
{
    uint8_t changed[sizeof HSSLMS_H10_SIG];

    memcpy(changed, HSSLMS_H10_SIG, sizeof changed);
    put32(&changed[SIG_Q], H10_LEAVES);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_h10(changed, sizeof changed));
    TEST_ASSERT_EQUAL_UINT32(0u, hashes);
    /* The last leaf is in the tree, and is not the one that signed. */
    put32(&changed[SIG_Q], H10_LEAVES - 1u);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_h10(changed, sizeof changed));
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, hashes);
}

/* Each length is an allocation of its own, as in verify_prefix. */
static void test_a_height_10_signature_of_another_length_is_refused(void)
{
    static const uint16_t lens[] = { sizeof HSSLMS_H10_SIG - 1u, sizeof HSSLMS_H10_SIG + 1u };
    uint8_t i;

    for (i = 0u; i < sizeof lens / sizeof lens[0]; i++) {
        uint8_t     *own = calloc(lens[i], 1u);
        tfw_status_t st;

        TEST_ASSERT_NOT_NULL(own);
        memcpy(own, HSSLMS_H10_SIG,
               lens[i] < sizeof HSSLMS_H10_SIG ? lens[i] : sizeof HSSLMS_H10_SIG);
        st = verify_h10(own, lens[i]);
        free(own);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, st);
        TEST_ASSERT_EQUAL_UINT32(0u, hashes);
    }
}

/* Two levels of different heights: each level's length is its own key's. */
static tfw_status_t verify_h10_h5(const uint8_t at[sizeof HSSLMS_H10_H5_SIG])
{
    memcpy(pub, HSSLMS_H10_PUB, sizeof pub);
    put32(&pub[PUB_LEVELS], 2u);
    hashes = 0u;
    return tfw_hsslms_verify(pub, sizeof pub, HSSLMS_H10_MSG, sizeof HSSLMS_H10_MSG,
                             at, sizeof HSSLMS_H10_H5_SIG);
}

static void test_a_tree_of_height_5_under_one_of_height_10_verifies(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, verify_h10_h5(HSSLMS_H10_H5_SIG));
}

/* The level above signed the key, so only the set it names refuses it. The
 * second signature names the same set, as in the public key's case. */
static void test_a_signed_next_key_of_an_unknown_set_is_refused(void)
{
    static uint8_t changed[sizeof HSSLMS_H10_H5_SIG];
    const uint16_t second = SIG_Q + sizeof HSSLMS_H10_NEXT_UNKNOWN;

    memcpy(changed, HSSLMS_H10_H5_SIG, sizeof changed);
    memcpy(&changed[SIG_Q], HSSLMS_H10_NEXT_UNKNOWN, sizeof HSSLMS_H10_NEXT_UNKNOWN);
    put32(&changed[second + SIG_LMS - SIG_Q], LMS_H25 + 1u);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, verify_h10_h5(changed));
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, hashes);

    /* A key that was not signed is no key: its set is not looked at. */
    changed[second - 1u] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_h10_h5(changed));
}

static void test_one_changed_byte_of_message_signature_or_key_is_refused(void)
{
    uint16_t i;

    for (i = 0u; i < sizeof HSSLMS_TC1_MSG; i = (uint16_t)(i + 7u)) {
        msg[i] ^= 0x01u;
        TEST_ASSERT_EQUAL_MESSAGE(TFW_ERR_CRYPTO, verify(), "message");
        msg[i] ^= 0x01u;
    }
    /* The number of levels and the leaf, byte by byte; then a step below the 32
     * bytes of a hash, so one byte of every value of both levels changes. */
    for (i = 0u; i < sizeof HSSLMS_TC1_SIG; i = (uint16_t)(i + (i < SIG_OTS ? 1u : 31u))) {
        sig[i] ^= 0x01u;
        TEST_ASSERT_EQUAL_MESSAGE(TFW_ERR_CRYPTO, verify(), "signature");
        sig[i] ^= 0x01u;
    }
    for (i = 0u; i < sizeof pub; i++) {
        pub[i] ^= 0x01u;
        TEST_ASSERT_NOT_EQUAL_MESSAGE(TFW_OK, verify(), "key");
        pub[i] ^= 0x01u;
    }
    TEST_ASSERT_EQUAL(TFW_OK, verify());
}

/* The first `len` bytes of sig, in an allocation that ends where they do. */
static tfw_status_t verify_prefix(uint16_t len)
{
    /* One more in front, so no allocation is empty and no pointer is null. */
    uint8_t     *own = malloc((size_t)len + 1u);
    tfw_status_t st;

    TEST_ASSERT_NOT_NULL(own);
    memcpy(&own[1], sig, len);
    hashes = 0u;
    st = tfw_hsslms_verify(pub, sizeof pub, msg, sizeof HSSLMS_TC1_MSG, &own[1], len);
    free(own);
    return st;
}

/* A level that is cut short is refused before a byte of it is hashed. One byte
 * too many is refused as well. */
static void test_every_prefix_of_a_signature_is_refused(void)
{
    uint16_t whole;
    uint16_t len;
    uint32_t first;

    for (len = 0u; len < SIG_SECOND; len++) {
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_prefix(len));
        TEST_ASSERT_EQUAL_UINT32(0u, hashes);
    }
    /* From here the first level is whole and costs its hashes each time, so the
     * second is cut at every value; the single tree below is cut at every byte. */
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_prefix(SIG_SECOND));
    first = hashes;
    for (len = SIG_SECOND + 1u; len < sizeof HSSLMS_TC1_SIG; len = (uint16_t)(len + 31u)) {
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_prefix(len));
        TEST_ASSERT_EQUAL_UINT32(first, hashes);
    }
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_len(sizeof HSSLMS_TC1_SIG + 1u));

    whole = single_tree();
    for (len = 0u; len < whole; len++) {
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_prefix(len));
        TEST_ASSERT_EQUAL_UINT32(0u, hashes);
    }
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify_len((uint16_t)(whole + 1u)));
    TEST_ASSERT_EQUAL(TFW_OK, verify_len(whole));
}

/* No hash covers a type code of the signature: only the comparison with the
 * key's refuses another one. */
static void test_a_type_code_that_is_not_the_keys_is_refused(void)
{
    put32(&sig[SIG_LMS], LMS_H10);
    refused_before_hashing(TFW_ERR_CRYPTO);
    put32(&sig[SIG_LMS], LMS_H5);
    put32(&sig[SIG_OTS], OTS_W4);
    refused_before_hashing(TFW_ERR_CRYPTO);
}

/* The signature names the key's code each time, so the two agree. */
static void test_an_unknown_type_code_is_refused(void)
{
    static const uint32_t lms[] = { 0u, LMS_H5 - 1u, LMS_H25 + 1u, ERASED };
    static const uint32_t ots[] = { 0u, 1u, 2u, OTS_W4, OTS_W8 + 1u, ERASED };
    uint8_t i;

    for (i = 0u; i < sizeof lms / sizeof lms[0]; i++) {
        put32(&pub[PUB_LMS], lms[i]);
        put32(&sig[SIG_LMS], lms[i]);
        refused_before_hashing(TFW_ERR_UNSUPPORTED);
    }
    put32(&pub[PUB_LMS], LMS_H5);
    put32(&sig[SIG_LMS], LMS_H5);
    for (i = 0u; i < sizeof ots / sizeof ots[0]; i++) {
        put32(&pub[PUB_OTS], ots[i]);
        put32(&sig[SIG_OTS], ots[i]);
        refused_before_hashing(TFW_ERR_UNSUPPORTED);
    }
}

/* Genuine, but its first level is LM-OTS with w = 4. */
static void test_rfc8554_test_case_2_is_refused_by_its_ots_type(void)
{
    hashes = 0u;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED,
                      tfw_hsslms_verify(HSSLMS_TC2_PUB, sizeof HSSLMS_TC2_PUB,
                                        HSSLMS_TC2_MSG, sizeof HSSLMS_TC2_MSG,
                                        HSSLMS_TC2_SIG, sizeof HSSLMS_TC2_SIG));
    TEST_ASSERT_EQUAL_UINT32(0u, hashes);
}

static void test_a_leaf_number_past_the_tree_is_refused(void)
{
    put32(&sig[SIG_Q], 32u);
    refused_before_hashing(TFW_ERR_CRYPTO);
    put32(&sig[SIG_Q], ERASED);
    refused_before_hashing(TFW_ERR_CRYPTO);
}

/* The whole key, then each field alone. Where a field has a twin in the
 * signature, the twin agrees with it. */
static void test_an_erased_key_is_refused(void)
{
    static const uint32_t levels[] = { ERASED, 0u, 9u };
    uint8_t i;

    memset(pub, 0xFF, sizeof pub);
    put32(&sig[SIG_NSPK], ERASED - 1u);
    refused_before_hashing(TFW_ERR_UNSUPPORTED);

    setUp();
    for (i = 0u; i < sizeof levels / sizeof levels[0]; i++) {
        put32(&pub[PUB_LEVELS], levels[i]);
        put32(&sig[SIG_NSPK], levels[i] - 1u);
        refused_before_hashing(TFW_ERR_UNSUPPORTED);
    }

    setUp();
    memset(&pub[PUB_I], 0xFF, PUB_K - PUB_I);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify());

    setUp();
    memset(&pub[PUB_K], 0xFF, sizeof pub - PUB_K);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify());
}

static void test_a_message_past_the_buffer_is_refused(void)
{
    hashes = 0u;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED,
                      tfw_hsslms_verify(pub, sizeof pub, msg, TFW_HSSLMS_MSG_MAX + 1u,
                                        sig, sizeof HSSLMS_TC1_SIG));
    TEST_ASSERT_EQUAL_UINT32(0u, hashes);
    /* The longest one is read, and is not the signed one. */
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      tfw_hsslms_verify(pub, sizeof pub, msg, TFW_HSSLMS_MSG_MAX,
                                        sig, sizeof HSSLMS_TC1_SIG));
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, hashes);
}

/* The digest is written each time, so only the status says it cannot be used. */
static void test_a_hash_that_fails_is_a_refusal(void)
{
    uint32_t all;
    uint32_t i;

    TEST_ASSERT_EQUAL(TFW_OK, verify());
    all = hashes;
    /* The first is the message's, the next a chain's; the last eight are the
     * second tree's: its LM-OTS key, its leaf, five nodes, and one chain's end. */
    for (i = 1u; i <= 2u; i++) {
        hash_fails_at = i;
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify());
    }
    for (i = 0u; i < 8u; i++) {
        hash_fails_at = all - i;
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, verify());
    }
}

static void test_a_missing_argument_or_a_key_of_another_length_is_refused(void)
{
    const uint16_t m = sizeof HSSLMS_TC1_MSG;
    const uint16_t s = sizeof HSSLMS_TC1_SIG;

    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_hsslms_verify(NULL, sizeof pub, msg, m, sig, s));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_hsslms_verify(pub, sizeof pub, NULL, m, sig, s));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_hsslms_verify(pub, sizeof pub, msg, m, NULL, s));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_hsslms_verify(pub, sizeof pub - 1u, msg, m, sig, s));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_hsslms_verify(pub, sizeof pub + 1u, msg, m, sig, s));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rfc8554_test_case_1_verifies);
    RUN_TEST(test_a_single_tree_verifies);
    RUN_TEST(test_a_tree_of_height_20_verifies);
    RUN_TEST(test_a_tree_of_height_10_verifies);
    RUN_TEST(test_a_leaf_number_past_a_tree_of_height_10_is_refused);
    RUN_TEST(test_a_height_10_signature_of_another_length_is_refused);
    RUN_TEST(test_a_tree_of_height_5_under_one_of_height_10_verifies);
    RUN_TEST(test_a_signed_next_key_of_an_unknown_set_is_refused);
    RUN_TEST(test_one_changed_byte_of_message_signature_or_key_is_refused);
    RUN_TEST(test_every_prefix_of_a_signature_is_refused);
    RUN_TEST(test_a_type_code_that_is_not_the_keys_is_refused);
    RUN_TEST(test_an_unknown_type_code_is_refused);
    RUN_TEST(test_rfc8554_test_case_2_is_refused_by_its_ots_type);
    RUN_TEST(test_a_leaf_number_past_the_tree_is_refused);
    RUN_TEST(test_an_erased_key_is_refused);
    RUN_TEST(test_a_message_past_the_buffer_is_refused);
    RUN_TEST(test_a_hash_that_fails_is_a_refusal);
    RUN_TEST(test_a_missing_argument_or_a_key_of_another_length_is_refused);
    return UNITY_END();
}
