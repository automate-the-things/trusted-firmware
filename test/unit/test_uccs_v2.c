/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The version-2 claims set (#283): the version-1 UCCS grown by eat_profile
 * (RFC 9711 section 4.3.2, key 265), whose URI ends in the version, and
 * submods (section 4.2.18, key 266) carrying the A6 record's Detached
 * Submodule Digest (section 4.2.18.2) under the name "a6". Owner, Tenant Agent
 * 20:40Z, item 388 c: "issue 283: take the digest at each attestation
 * certificate request, and the template may grow as long as it carries a
 * version." Built with -DTFW_FEATURE_HSM=1, beside version 1 in the same
 * build, which must stay the 151 bytes TFWV_UCCS pins.
 */
#include <string.h>
#include "unity.h"
#include "uccs.h"
#include "uccs_v2.h"
#include "uccs_vectors.h"
#include "tfw/protocol.h"
#include "hsm_digest.h"
#include "hsm_record.h"

static const uint8_t NONCE[]  = TFWV_UCCS_NONCE;
static const uint8_t UEID[]   = TFWV_UCCS_UEID;
static const uint8_t FWHASH[] = TFWV_UCCS_FWHASH;
static const uint8_t V1[]     = TFWV_UCCS;

/* The empty record's version-2 claims set over NONCE, UEID and FWHASH. Made
 * once by a python3 script from the field list, not from the C: A5; 0A 58 20
 * nonce; 19 01 00 51 01 ueid; 19 01 09 78 35 and the 53-byte URI; 19 01 0A A1
 * 62 "a6" and 82 2F 58 20 SHA-256(A1 3A 00 01 18 54 A3 01 00 02 00 03 80);
 * then 19 01 11 81 82 19 01 02 58 54 and the 84-byte CoSWID copied from
 * TFWV_UCCS. */
static const uint8_t WANT_V2[] = {
    0xA5, 0x0A, 0x58, 0x20, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13,
    0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
    0x19, 0x01, 0x00, 0x51, 0x01, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6, 0x07,
    0x18, 0x29, 0x3A, 0x4B, 0x5C, 0x6D, 0x7E, 0x8F, 0x90, 0x19, 0x01, 0x09,
    0x78, 0x35, 0x68, 0x74, 0x74, 0x70, 0x73, 0x3A, 0x2F, 0x2F, 0x67, 0x69,
    0x74, 0x68, 0x75, 0x62, 0x2E, 0x63, 0x6F, 0x6D, 0x2F, 0x6A, 0x65, 0x72,
    0x65, 0x6D, 0x79, 0x68, 0x61, 0x68, 0x6E, 0x2F, 0x74, 0x72, 0x75, 0x73,
    0x74, 0x65, 0x64, 0x2D, 0x66, 0x69, 0x72, 0x6D, 0x77, 0x61, 0x72, 0x65,
    0x2F, 0x75, 0x63, 0x63, 0x73, 0x2F, 0x32, 0x19, 0x01, 0x0A, 0xA1, 0x62,
    0x61, 0x36, 0x82, 0x2F, 0x58, 0x20, 0xFE, 0xCD, 0xC3, 0x91, 0xE0, 0xF9,
    0x49, 0xCB, 0xD6, 0xAC, 0x73, 0xA0, 0xCB, 0xE9, 0x0A, 0x1C, 0x21, 0x1C,
    0x10, 0xF0, 0x48, 0x97, 0x86, 0x31, 0x00, 0x61, 0x82, 0x1B, 0x6D, 0xF5,
    0x9B, 0x2F, 0x19, 0x01, 0x11, 0x81, 0x82, 0x19, 0x01, 0x02, 0x58, 0x54,
    0xA5, 0x00, 0x50, 0xBC, 0xC7, 0x10, 0x07, 0x1A, 0x66, 0x53, 0xC1, 0x96,
    0x7E, 0xF0, 0xD3, 0xD5, 0xED, 0xE4, 0x21, 0x01, 0x63, 0x74, 0x66, 0x77,
    0x02, 0xA2, 0x18, 0x1F, 0x63, 0x74, 0x66, 0x77, 0x18, 0x21, 0x01, 0x03,
    0xA1, 0x11, 0xA2, 0x07, 0x82, 0x01, 0x58, 0x20, 0xBA, 0x78, 0x16, 0xBF,
    0x8F, 0x01, 0xCF, 0xEA, 0x41, 0x41, 0x40, 0xDE, 0x5D, 0xAE, 0x22, 0x23,
    0xB0, 0x03, 0x61, 0xA3, 0x96, 0x17, 0x7A, 0x9C, 0xB4, 0x10, 0xFF, 0x61,
    0xF2, 0x00, 0x15, 0xAD, 0x18, 0x18, 0x63, 0x61, 0x70, 0x70, 0x0C, 0x00,
};

/* Offsets from the field list: nonce claim 3 + 32 after the map byte, ueid
 * claim 5 + 16, eat_profile 5 + 53, submods 7 + 36, measurements 94. */
#define OFF_PROFILE_URI 62u
#define PROFILE_URI_LEN 53u
#define OFF_SUBMODS     115u
#define OFF_DSD         122u
#define MEAS_LEN        94u

static uint8_t      buf[TFW_UCCS_V2_LEN + 8u];
static tfw_writer_t w;
static uint8_t      dsd[TFW_HSM_DSD_LEN];

void setUp(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    memset(buf, 0xCC, sizeof buf);
    tfw_writer_init(&w, buf, TFW_UCCS_V2_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(dsd));
}

void tearDown(void) {}

static tfw_status_t encode_v2(tfw_writer_t *wr, const uint8_t *d)
{
    return tfw_uccs_encode_v2(wr, NONCE, TFW_ALIAS_NONCE_LEN, UEID, FWHASH, d);
}

static void test_v2_is_the_bytes_the_literal_pins(void)
{
    TEST_ASSERT_EQUAL_UINT(TFW_UCCS_V2_LEN, sizeof WANT_V2);
    TEST_ASSERT_EQUAL(TFW_OK, encode_v2(&w, dsd));
    TEST_ASSERT_EQUAL_UINT8(TFW_UCCS_V2_LEN, tfw_writer_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(WANT_V2, buf, TFW_UCCS_V2_LEN);
}

static void test_v2_carries_the_version(void)
{
    static const char uri[] = "https://github.com/jeremyhahn/trusted-firmware/uccs/2";
    static const uint8_t claim[] = { 0x19, 0x01, 0x09, 0x78, PROFILE_URI_LEN };

    TEST_ASSERT_EQUAL(TFW_OK, encode_v2(&w, dsd));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(claim, &buf[OFF_PROFILE_URI - sizeof claim], sizeof claim);
    TEST_ASSERT_EQUAL_MEMORY(uri, &buf[OFF_PROFILE_URI], PROFILE_URI_LEN);
    TEST_ASSERT_EQUAL_HEX8('0' + TFW_UCCS_VERSION, buf[OFF_PROFILE_URI + PROFILE_URI_LEN - 1u]);
}

static void test_v2_submods_carries_the_dsd_verbatim(void)
{
    static const uint8_t claim[] = { 0x19, 0x01, 0x0A, 0xA1, 0x62, 0x61, 0x36 };
    static const uint8_t alg[]   = { 0x82, 0x2F, 0x58, 0x20 };
    uint8_t mine[TFW_HSM_DSD_LEN];

    /* Not the record's: the encoder copies what it is handed, never hashes. */
    for (uint8_t i = 0u; i < TFW_HSM_DSD_LEN; i++) {
        mine[i] = (i < 4u) ? alg[i] : (uint8_t)(0x40u + i);
    }
    TEST_ASSERT_EQUAL(TFW_OK, encode_v2(&w, mine));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(claim, &buf[OFF_SUBMODS], sizeof claim);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(mine, &buf[OFF_DSD], TFW_HSM_DSD_LEN);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(alg, &buf[OFF_DSD], sizeof alg);
}

static void test_v2_keeps_the_ueid_where_the_csr_reads_it(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, encode_v2(&w, dsd));
    TEST_ASSERT_EQUAL_HEX8(0x01u, buf[TFW_UCCS_OFF_UEID]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UEID, &buf[TFW_UCCS_OFF_UEID + 1u], TFW_UCCS_UEID_LEN - 1u);
}

static void test_v2_measurements_match_v1s(void)
{
    uint8_t      one[TFW_UCCS_LEN];
    tfw_writer_t w1;

    tfw_writer_init(&w1, one, TFW_UCCS_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode(&w1, NONCE, TFW_ALIAS_NONCE_LEN, UEID, FWHASH));
    TEST_ASSERT_EQUAL(TFW_OK, encode_v2(&w, dsd));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&one[TFW_UCCS_LEN - MEAS_LEN],
                                 &buf[TFW_UCCS_V2_LEN - MEAS_LEN], MEAS_LEN);
}

static void test_v1_is_unchanged_in_an_hsm_build(void)
{
    tfw_writer_init(&w, buf, TFW_UCCS_LEN);
    TEST_ASSERT_EQUAL_UINT8(TFWV_UCCS_LEN, TFW_UCCS_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode(&w, NONCE, TFW_ALIAS_NONCE_LEN, UEID, FWHASH));
    TEST_ASSERT_EQUAL_UINT8(TFW_UCCS_LEN, tfw_writer_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V1, buf, TFWV_UCCS_LEN);
}

static void test_a_changed_record_changes_the_claim(void)
{
    uint8_t      a[TFW_UCCS_V2_LEN];
    uint8_t      b[TFW_UCCS_V2_LEN];
    uint8_t      d[TFW_HSM_DSD_LEN];
    tfw_writer_t wa;
    tfw_writer_t wb;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 2u, TFW_OK, 7u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(d));
    tfw_writer_init(&wa, a, TFW_UCCS_V2_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, encode_v2(&wa, d));

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 2u, 1u, 7u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(d));
    tfw_writer_init(&wb, b, TFW_UCCS_V2_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, encode_v2(&wb, d));

    TEST_ASSERT_EQUAL_HEX8_ARRAY(a, b, OFF_DSD + 4u);
    TEST_ASSERT_TRUE(memcmp(&a[OFF_DSD + 4u], &b[OFF_DSD + 4u], 32u) != 0);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&a[OFF_DSD + TFW_HSM_DSD_LEN], &b[OFF_DSD + TFW_HSM_DSD_LEN],
                                 TFW_UCCS_V2_LEN - OFF_DSD - TFW_HSM_DSD_LEN);
}

static void test_a_wrong_nonce_width_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
                      tfw_uccs_encode_v2(&w, NONCE, 31u, UEID, FWHASH, dsd));
}

static void test_a_short_writer_is_refused(void)
{
    tfw_writer_t small;

    tfw_writer_init(&small, buf, (uint8_t)(TFW_UCCS_V2_LEN - 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, encode_v2(&small, dsd));
    TEST_ASSERT_FALSE(tfw_writer_ok(&small));
    TEST_ASSERT_EQUAL_HEX8(0xCCu, buf[TFW_UCCS_V2_LEN - 1u]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_v2_is_the_bytes_the_literal_pins);
    RUN_TEST(test_v2_carries_the_version);
    RUN_TEST(test_v2_submods_carries_the_dsd_verbatim);
    RUN_TEST(test_v2_keeps_the_ueid_where_the_csr_reads_it);
    RUN_TEST(test_v2_measurements_match_v1s);
    RUN_TEST(test_v1_is_unchanged_in_an_hsm_build);
    RUN_TEST(test_a_changed_record_changes_the_claim);
    RUN_TEST(test_a_wrong_nonce_width_is_refused);
    RUN_TEST(test_a_short_writer_is_refused);
    return UNITY_END();
}
