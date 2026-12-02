/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * A6, the record as evidence (#283): its Claims-Set and SHA-256 Detached
 * Submodule Digest, over a RAM store of its own. The byte source is go-xkms
 * pkg/attestation/securityevent at v0.65.0-alpha (go-xkms #2204): claims.go
 * (ClaimKey -71765, record keys count 1, dropped 2, entries 3; entry keys
 * at 1, kind 2, what 3, result 4; Encode in RFC 8949 section 4.2.1 core
 * deterministic encoding) and digest.go (DetachedDigest, [alg, digest] with
 * SHA-256 = -16). xkms/go.mod pins an older go-xkms without that package, so
 * no Go test here can call Encode; the vectors below follow it by hand.
 */

#include <string.h>
#include "unity.h"
#include "hsm_digest.h"
#include "hsm_record.h"
#include "hsm_store.h"

/* A1 3A 00 01 18 54 A3 01 <count> 02 <dropped> 03 <array>: the bytes before
 * the first entry when count and dropped are each one byte. */
#define HEAD_LEN 13u

static uint8_t  buf[TFW_HSM_CLAIMS_MAX];
static uint16_t len;

/* The store, in RAM, with a head read that can be made to fail. */
static tfw_hsm_store_head_t g_head;
static tfw_hsm_entry_t      g_slot[TFW_HSM_RECORD_MAX];
static tfw_status_t         g_head_get_st;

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

void setUp(void)
{
    g_head_get_st = TFW_OK;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    memset(buf, 0, sizeof buf);
    len = 0u;
}

void tearDown(void) {}

static void encode(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_encode(buf, sizeof buf, &len));
}

static void test_an_empty_record_encodes_as_the_go_xkms_claims_set(void)
{
    static const uint8_t want[] = { 0xA1, 0x3A, 0x00, 0x01, 0x18, 0x54, 0xA3,
                                    0x01, 0x00, 0x02, 0x00, 0x03, 0x80 };

    encode();
    TEST_ASSERT_EQUAL_UINT16(sizeof want, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, buf, sizeof want);
}

static void test_one_entry_encodes_every_field(void)
{
    static const uint8_t want[] = { 0xA1, 0x3A, 0x00, 0x01, 0x18, 0x54, 0xA3,
                                    0x01, 0x01, 0x02, 0x00, 0x03, 0x81,
                                    0xA4, 0x01, 0x1A, 0x01, 0x02, 0x03, 0x04,
                                    0x02, 0x03, 0x03, 0x02, 0x04, 0x05 };

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 2u, 5u, 0x01020304u));
    encode();
    TEST_ASSERT_EQUAL_UINT16(sizeof want, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, buf, sizeof want);
}

/* One entry whose `at` is `at`: its bytes from the entry's `at` value on. */
static void assert_at(uint32_t at, const uint8_t *want, uint16_t n)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_SIGNAL, 1u, TFW_OK, at));
    encode();
    TEST_ASSERT_EQUAL_HEX8(0xA4u, buf[HEAD_LEN]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, buf[HEAD_LEN + 1u]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, &buf[HEAD_LEN + 2u], n);
    TEST_ASSERT_EQUAL_HEX8(0x02u, buf[HEAD_LEN + 2u + n]);
    TEST_ASSERT_EQUAL_UINT16(HEAD_LEN + 2u + n + 6u, len);
}

static void test_values_take_their_shortest_form(void)
{
    static const uint8_t a23[]    = { 0x17 };
    static const uint8_t a24[]    = { 0x18, 0x18 };
    static const uint8_t a255[]   = { 0x18, 0xFF };
    static const uint8_t a256[]   = { 0x19, 0x01, 0x00 };
    static const uint8_t a65536[] = { 0x1A, 0x00, 0x01, 0x00, 0x00 };
    static const uint8_t r24[]    = { 0x04, 0x18, 0x18 };

    assert_at(23u, a23, sizeof a23);
    assert_at(24u, a24, sizeof a24);
    assert_at(255u, a255, sizeof a255);
    assert_at(256u, a256, sizeof a256);
    assert_at(65536u, a65536, sizeof a65536);

    /* result 24: A4 01 00 02 03 03 01 then 04 18 18 */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 1u, 24u, 0u));
    encode();
    TEST_ASSERT_EQUAL_UINT16(HEAD_LEN + 7u + sizeof r24, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(r24, &buf[HEAD_LEN + 7u], sizeof r24);
}

static void test_a_full_record_carries_its_dropped_count(void)
{
    static const uint8_t want[] = { 0xA1, 0x3A, 0x00, 0x01, 0x18, 0x54, 0xA3,
                                    0x01, 0x18, 0x20, 0x02, 0x19, 0x01, 0x2C,
                                    0x03, 0x98, 0x20 };
    uint16_t expect = sizeof want;

    for (uint8_t i = 0u; i < TFW_HSM_RECORD_MAX; i++) {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_SIGNAL, i, TFW_OK, 100u + i));
        /* A4 01 18 at 02 01 03 what 04 00; `what` takes 18 xx from 24 */
        expect = (uint16_t)(expect + 10u + (i >= 24u ? 1u : 0u));
    }
    for (uint16_t i = 0u; i < 300u; i++) {
        TEST_ASSERT_EQUAL(TFW_ERR_NO_SLOT, tfw_hsm_record_append(TFW_HSM_REC_SIGNAL, 1u, TFW_OK, i));
    }
    encode();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, buf, sizeof want);
    TEST_ASSERT_EQUAL_UINT16(expect, len);
    TEST_ASSERT_TRUE(len <= TFW_HSM_CLAIMS_MAX);
}

static void test_dropped_saturates_in_the_encoding(void)
{
    static const uint8_t want[] = { 0x02, 0x19, 0xFF, 0xFF, 0x03, 0x98, 0x20 };

    for (uint8_t i = 0u; i < TFW_HSM_RECORD_MAX; i++) {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_SIGNAL, i, TFW_OK, i));
    }
    for (uint32_t i = 0u; i < TFW_HSM_RECORD_DROPPED_MAX + 2u; i++) {
        TEST_ASSERT_EQUAL(TFW_ERR_NO_SLOT, tfw_hsm_record_append(TFW_HSM_REC_SIGNAL, 1u, TFW_OK, i));
    }
    encode();
    /* A1 3A 00 01 18 54 A3 01 18 20, then dropped */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, &buf[10], sizeof want);
}

static void test_a_short_buffer_is_refused(void)
{
    uint8_t  out[HEAD_LEN];
    uint16_t n = 0xBEEFu;

    memset(out, 0xAA, sizeof out);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_hsm_claims_encode(out, HEAD_LEN - 1u, &n));
    TEST_ASSERT_EQUAL_HEX16(0xBEEFu, n);
    for (uint16_t i = 0u; i < sizeof out; i++) {
        TEST_ASSERT_EQUAL_HEX8(0xAAu, out[i]);
    }
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_encode(out, HEAD_LEN, &n));
    TEST_ASSERT_EQUAL_UINT16(HEAD_LEN, n);
}

static void test_the_detached_digest_is_sha256_of_the_claims_set(void)
{
    /* SHA-256 of a13a00011854a3010002000380, test 1's bytes, by Python's hashlib */
    static const uint8_t want[TFW_HSM_DSD_LEN] = {
        0x82, 0x2F, 0x58, 0x20,
        0xfe, 0xcd, 0xc3, 0x91, 0xe0, 0xf9, 0x49, 0xcb, 0xd6, 0xac, 0x73, 0xa0,
        0xcb, 0xe9, 0x0a, 0x1c, 0x21, 0x1c, 0x10, 0xf0, 0x48, 0x97, 0x86, 0x31,
        0x00, 0x61, 0x82, 0x1b, 0x6d, 0xf5, 0x9b, 0x2f
    };
    uint8_t out[TFW_HSM_DSD_LEN];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(out));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, out, sizeof want);
}

static void test_a_changed_entry_changes_the_digest(void)
{
    uint8_t a[TFW_HSM_DSD_LEN];
    uint8_t b[TFW_HSM_DSD_LEN];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 2u, TFW_OK, 7u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(a));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 2u, 1u, 7u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(b));

    TEST_ASSERT_EQUAL_HEX8_ARRAY(a, b, 4u);
    TEST_ASSERT_TRUE(memcmp(&a[4], &b[4], 32u) != 0);
}

static void test_the_spare_byte_is_never_encoded(void)
{
    static const uint8_t want[] = { 0xA4, 0x01, 0x1A, 0x01, 0x02, 0x03, 0x04,
                                    0x02, 0x03, 0x03, 0x02, 0x04, 0x05 };
    tfw_hsm_entry_t e;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 2u, 5u, 0x01020304u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_store_get(0u, &e));
    e.spare = 0x7Fu;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_store_put(0u, &e));
    encode();
    TEST_ASSERT_EQUAL_UINT16(HEAD_LEN + sizeof want, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, &buf[HEAD_LEN], sizeof want);
}

/* #283 Codex P1: with the head unreadable the record has no count, so the
 * encoder would read no entry; it must not then pass the empty record's
 * Claims-Set or digest off as the device's evidence. */
static void test_a_failed_head_read_fails_the_claims_set_and_leaves_it(void)
{
    uint8_t  out[TFW_HSM_CLAIMS_MAX];
    uint16_t olen = 0xAAAAu;

    memset(out, 0xAA, sizeof(out));
    g_head_get_st = TFW_ERR_NO_STORE;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_NO_STORE, tfw_hsm_claims_encode(out, sizeof(out), &olen));
    TEST_ASSERT_EQUAL_UINT16(0xAAAAu, olen);
    for (size_t i = 0u; i < sizeof(out); i++) {
        TEST_ASSERT_EQUAL_HEX8(0xAAu, out[i]);
    }
}

static void test_a_failed_head_read_fails_the_digest_and_leaves_it(void)
{
    uint8_t dsd[TFW_HSM_DSD_LEN];

    memset(dsd, 0xAA, sizeof(dsd));
    g_head_get_st = TFW_ERR_NO_STORE;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_NO_STORE, tfw_hsm_claims_dsd(dsd));
    for (size_t i = 0u; i < sizeof(dsd); i++) {
        TEST_ASSERT_EQUAL_HEX8(0xAAu, dsd[i]);
    }
}

/* A head counting past the record's bound encodes as a full record, as the
 * record itself reads it. */
static void test_a_head_past_the_bound_encodes_as_full(void)
{
    static const uint8_t want[] = { 0xA1, 0x3A, 0x00, 0x01, 0x18, 0x54, 0xA3,
                                    0x01, 0x18, 0x20, 0x02, 0x00,
                                    0x03, 0x98, 0x20 };
    static const uint8_t entry[] = { 0xA4, 0x01, 0x00, 0x02, 0x00,
                                     0x03, 0x00, 0x04, 0x00 };
    tfw_hsm_store_head_t head;

    memset(&head, 0, sizeof head);
    head.n = 40u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_store_head_put(&head));
    encode();
    TEST_ASSERT_EQUAL_UINT16(sizeof want + TFW_HSM_RECORD_MAX * sizeof entry, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, buf, sizeof want);
    for (uint8_t i = 0u; i < TFW_HSM_RECORD_MAX; i++) {
        TEST_ASSERT_EQUAL_HEX8_ARRAY(entry, &buf[sizeof want + (size_t)i * sizeof entry], sizeof entry);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_an_empty_record_encodes_as_the_go_xkms_claims_set);
    RUN_TEST(test_one_entry_encodes_every_field);
    RUN_TEST(test_values_take_their_shortest_form);
    RUN_TEST(test_a_full_record_carries_its_dropped_count);
    RUN_TEST(test_dropped_saturates_in_the_encoding);
    RUN_TEST(test_a_short_buffer_is_refused);
    RUN_TEST(test_the_detached_digest_is_sha256_of_the_claims_set);
    RUN_TEST(test_a_changed_entry_changes_the_digest);
    RUN_TEST(test_the_spare_byte_is_never_encoded);
    RUN_TEST(test_a_failed_head_read_fails_the_claims_set_and_leaves_it);
    RUN_TEST(test_a_failed_head_read_fails_the_digest_and_leaves_it);
    RUN_TEST(test_a_head_past_the_bound_encodes_as_full);
    return UNITY_END();
}
