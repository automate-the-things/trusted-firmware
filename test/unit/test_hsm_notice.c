/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The tamper-event record (src/core/hsm_notice.c), version 1 of the contract
 * in trusted-imx95's docs/hsm-self-defence/a55-tamper-response-design.md. The
 * expected bytes are the contract's vectors, literals: a mismatch is a wire
 * break, not a test to update.
 */
#include <string.h>
#include "unity.h"
#include "tfw/status.h"
#include "hsm_notice.h"
#include "hsm_port.h"

/* The mock port keeps the last record handed to it. */
static uint8_t      sent[TFW_HSM_NOTICE_LEN];
static uint8_t      n_sent;
static tfw_status_t notice_st;

tfw_status_t tfw_hsm_port_notice(const uint8_t *rec, uint8_t n)
{
    TEST_ASSERT_EQUAL_UINT8(sizeof sent, n);
    memcpy(sent, rec, sizeof sent);
    n_sent++;
    return notice_st;
}

void setUp(void)
{
    memset(sent, 0, sizeof sent);
    n_sent    = 0u;
    notice_st = TFW_OK;
}

void tearDown(void) {}

/* V1: TAMPER_ASSERTED, sequence 1, from the M7. */
static void test_the_record_is_the_contracts_vector(void)
{
    static const uint8_t v1[28] = {
        0x54u, 0x41u, 0x4Du, 0x50u, 0x01u, 0x00u, 0x1Cu, 0x00u, 0x01u, 0x00u,
        0x01u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x00u, 0x00u, 0x00u, 0x00u, 0xD5u, 0xADu, 0xB7u, 0x75u,
    };
    tfw_hsm_notice_t s;

    TEST_ASSERT_EQUAL_UINT8(sizeof v1, TFW_HSM_NOTICE_LEN);
    memset(&s, 0, sizeof s);
    tfw_hsm_notice_send(&s, TFW_HSM_NOTICE_TAMPER_ASSERTED);
    TEST_ASSERT_EQUAL_UINT8(1u, n_sent);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(v1, sent, sizeof v1);
}

/* Every byte of the sequence is little-endian in its place, a refused record
 * uses its number up, and the code sent last is the one kept. */
static void test_the_sequence_starts_at_one_and_rises(void)
{
    static const uint8_t high[8] = { 0x08u, 0x07u, 0x06u, 0x05u, 0x04u, 0x03u, 0x02u, 0x01u };
    tfw_hsm_notice_t     s;

    memset(&s, 0, sizeof s);
    for (uint8_t i = 1u; i <= 3u; i++) {
        uint8_t want[8] = { i };

        notice_st = i == 2u ? TFW_ERR_UNSUPPORTED : TFW_OK;
        tfw_hsm_notice_send(&s, TFW_HSM_NOTICE_SHUTDOWN_IMMINENT);
        TEST_ASSERT_EQUAL_UINT8(i, n_sent);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(want, &sent[12], sizeof want);
        TEST_ASSERT_EQUAL_HEX8(0x04u, sent[8]);
        TEST_ASSERT_EQUAL_HEX8(0x00u, sent[9]);
        TEST_ASSERT_EQUAL_HEX16(TFW_HSM_NOTICE_SHUTDOWN_IMMINENT, s.code);
    }
    s.seq = 0x0102030405060707uLL;
    tfw_hsm_notice_send(&s, TFW_HSM_NOTICE_TAMPER_ASSERTED);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(high, &sent[12], sizeof high);
    TEST_ASSERT_EQUAL_HEX16(TFW_HSM_NOTICE_TAMPER_ASSERTED, s.code);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_record_is_the_contracts_vector);
    RUN_TEST(test_the_sequence_starts_at_one_and_rises);
    return UNITY_END();
}
