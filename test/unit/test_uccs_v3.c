/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The version-3 claims set (#1555), the layout of the claims-layout ADR
 * (owner ruling 2040): eat_nonce, ueid, oemid (PEN 29377, uint), hwmodel and
 * measurements (273) with one CoSWID and one file-entry per layer. Pins the
 * fw and fw+app vectors byte for byte, and checks that versions 1 and 2, built
 * beside it with -DTFW_FEATURE_HSM=1, keep the bytes TFWV_UCCS and TFWV_UCCS_V2
 * pin.
 */
#include <string.h>
#include "unity.h"
#include "uccs.h"
#include "uccs_v2.h"
#include "uccs_v3.h"
#include "uccs_vectors.h"
#include "tfw/protocol.h"
#include "hsm_digest.h"
#include "hsm_record.h"

static const uint8_t NONCE[]   = TFWV_UCCS_NONCE;
static const uint8_t UEID[]    = TFWV_UCCS_UEID;
static const uint8_t FWHASH[]  = TFWV_UCCS_FWHASH;
static const uint8_t APPHASH[] = TFWV_UCCS_APPHASH;
static const uint8_t HWMODEL[] = TFWV_UCCS_HWMODEL;
static const uint8_t V1[]      = TFWV_UCCS;
static const uint8_t V2[]      = TFWV_UCCS_V2;
static const uint8_t V3_FW[]   = TFWV_UCCS_V3_FW;
static const uint8_t V3_APP[]  = TFWV_UCCS_V3_FW_APP;

/* Offsets from the ADR's decision 4 table: map 1, nonce 35, ueid 21. */
#define OFF_OEMID    57u
#define OFF_HWMODEL  63u
#define OFF_MEAS     75u
#define OFF_TAG_ID   88u   /* measurements 10, CoSWID map head, key, bstr head */
#define OFF_V1_TAG   70u   /* version 1: map 1, nonce 35, ueid 21, wrapper 10, 3 */

static uint8_t      buf[TFW_UCCS_V3_LEN_FW_APP + 8u];
static tfw_writer_t w;

void setUp(void)
{
    memset(buf, 0xCC, sizeof buf);
    tfw_writer_init(&w, buf, (uint8_t)TFW_UCCS_V3_LEN_FW_APP);
}

void tearDown(void) {}

static tfw_status_t encode_v3(tfw_writer_t *wr, const uint8_t *app)
{
    return tfw_uccs_encode_v3(wr, NONCE, TFW_ALIAS_NONCE_LEN, UEID, HWMODEL, FWHASH, app);
}

static void test_v3_fw_is_the_bytes_the_vector_pins(void)
{
    TEST_ASSERT_EQUAL_UINT(TFWV_UCCS_V3_FW_LEN, TFW_UCCS_V3_LEN_FW);
    TEST_ASSERT_EQUAL_UINT(TFW_UCCS_V3_LEN_FW, tfw_uccs_v3_len(0u));
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_UINT(TFW_UCCS_V3_LEN_FW, tfw_writer_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V3_FW, buf, TFWV_UCCS_V3_FW_LEN);
}

static void test_v3_fw_app_is_the_bytes_the_vector_pins(void)
{
    TEST_ASSERT_EQUAL_UINT(TFWV_UCCS_V3_FW_APP_LEN, TFW_UCCS_V3_LEN_FW_APP);
    TEST_ASSERT_EQUAL_UINT(TFW_UCCS_V3_LEN_FW_APP, tfw_uccs_v3_len(1u));
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, APPHASH));
    TEST_ASSERT_EQUAL_UINT(TFW_UCCS_V3_LEN_FW_APP, tfw_writer_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V3_APP, buf, TFWV_UCCS_V3_FW_APP_LEN);
}

static void test_v3_oemid_is_pen_29377_and_hwmodel_the_callers(void)
{
    static const uint8_t oemid[] = { 0x19, 0x01, 0x02, 0x19, 0x72, 0xC1 };
    static const uint8_t hwm[]   = { 0x19, 0x01, 0x03, 0x48 };

    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_HEX8(0xA5u, buf[0]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(oemid, &buf[OFF_OEMID], sizeof oemid);
    TEST_ASSERT_EQUAL_UINT(29377u, ((unsigned)buf[OFF_OEMID + 4u] << 8) | buf[OFF_OEMID + 5u]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(hwm, &buf[OFF_HWMODEL], sizeof hwm);
    TEST_ASSERT_EQUAL_MEMORY(HWMODEL, &buf[OFF_HWMODEL + sizeof hwm], TFW_UCCS_V3_HWMODEL_LEN);
}

static void test_v3_length_heads_follow_the_layer_set(void)
{
    /* 273: [[258, bstr]] with the CoSWID's length in its head, then the
     * evidence file array's head: one entry, or two. */
    static const uint8_t wrap[] = { 0x19, 0x01, 0x11, 0x81, 0x82, 0x19, 0x01, 0x02, 0x58 };
    static const uint8_t file_head[] = { 0x03, 0xA1, 0x11 };

    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(wrap, &buf[OFF_MEAS], sizeof wrap);
    TEST_ASSERT_EQUAL_HEX8(TFW_UCCS_V3_LEN_FW - OFF_MEAS - 10u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8(0x54u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file_head, &buf[OFF_MEAS + 10u + 35u], sizeof file_head);
    TEST_ASSERT_EQUAL_HEX8(0x81u, buf[OFF_MEAS + 10u + 38u]);

    tfw_writer_init(&w, buf, (uint8_t)TFW_UCCS_V3_LEN_FW_APP);
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, APPHASH));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(wrap, &buf[OFF_MEAS], sizeof wrap);
    TEST_ASSERT_EQUAL_HEX8(TFW_UCCS_V3_LEN_FW_APP - OFF_MEAS - 10u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8(0x80u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8(0x82u, buf[OFF_MEAS + 10u + 38u]);
}

static void test_v3_keeps_the_ueid_and_v1s_tag_id(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x01u, buf[TFW_UCCS_V3_OFF_UEID]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UEID, &buf[TFW_UCCS_V3_OFF_UEID + 1u], TFW_UCCS_UEID_LEN - 1u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V1[OFF_V1_TAG], &buf[OFF_TAG_ID], 16u);
}

static void test_a_short_writer_is_refused(void)
{
    tfw_writer_t small;

    tfw_writer_init(&small, buf, (uint8_t)(TFW_UCCS_V3_LEN_FW - 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, encode_v3(&small, NULL));
    TEST_ASSERT_FALSE(tfw_writer_ok(&small));
    TEST_ASSERT_EQUAL_HEX8(0xCCu, buf[TFW_UCCS_V3_LEN_FW - 1u]);

    tfw_writer_init(&small, buf, (uint8_t)TFW_UCCS_V3_LEN_FW);
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, encode_v3(&small, APPHASH));
}

static void test_a_wrong_nonce_width_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
                      tfw_uccs_encode_v3(&w, NONCE, 31u, UEID, HWMODEL, FWHASH, NULL));
}

static void test_v1_is_unchanged(void)
{
    uint8_t      one[TFW_UCCS_LEN];
    tfw_writer_t w1;

    tfw_writer_init(&w1, one, TFW_UCCS_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode(&w1, NONCE, TFW_ALIAS_NONCE_LEN, UEID, FWHASH));
    TEST_ASSERT_EQUAL_UINT8(TFWV_UCCS_LEN, tfw_writer_len(&w1));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V1, one, TFWV_UCCS_LEN);
}

static void test_v2_is_unchanged(void)
{
    uint8_t      two[TFW_UCCS_V2_LEN];
    uint8_t      dsd[TFW_HSM_DSD_LEN];
    tfw_writer_t w2;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(dsd));
    tfw_writer_init(&w2, two, TFW_UCCS_V2_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v2(&w2, NONCE, TFW_ALIAS_NONCE_LEN, UEID, FWHASH, dsd));
    TEST_ASSERT_EQUAL_UINT8(TFWV_UCCS_V2_LEN, tfw_writer_len(&w2));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V2, two, TFWV_UCCS_V2_LEN);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_v3_fw_is_the_bytes_the_vector_pins);
    RUN_TEST(test_v3_fw_app_is_the_bytes_the_vector_pins);
    RUN_TEST(test_v3_oemid_is_pen_29377_and_hwmodel_the_callers);
    RUN_TEST(test_v3_length_heads_follow_the_layer_set);
    RUN_TEST(test_v3_keeps_the_ueid_and_v1s_tag_id);
    RUN_TEST(test_a_short_writer_is_refused);
    RUN_TEST(test_a_wrong_nonce_width_is_refused);
    RUN_TEST(test_v1_is_unchanged);
    RUN_TEST(test_v2_is_unchanged);
    return UNITY_END();
}
