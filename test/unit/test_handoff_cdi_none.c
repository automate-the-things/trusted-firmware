/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * handoff.c linked with handoff_cdi_none.c, as the element, OPTIGA and
 * unattested tiers link it (#55): a valid record is still read -- its tier,
 * measurement and reset cause -- but its CDI is kept nowhere and never
 * offered, and the raw block is still zeroed.
 */
#include <string.h>
#include "unity.h"
#include "hal_mock.h"
#include "handoff.h"
#include "tfw/hal.h"
#include "tfw/boot.h"
#include "tfw/crypto.h"
#include "boot_measure.h"

static uint8_t g_cdi[32], g_meas[32];

void setUp(void)
{
    unsigned i;

    for (i = 0u; i < 32u; i++) {
        g_cdi[i]  = (uint8_t)(0x40u + i);
        g_meas[i] = (uint8_t)(0x80u + i);
    }
}

void tearDown(void) {}

static void test_handoff_cdi_none_has_no_store(void)
{
    TEST_ASSERT_NULL(tfw_boot_handoff_cdi_store());
}

static void test_handoff_cdi_none_reads_the_record_but_offers_no_cdi(void)
{
    uint8_t b[TFW_BOOT_HANDOFF_LEN], out[TFW_BOOT_MEASURE_LEN];
    uint8_t cause = 0u;
    unsigned i;

    tfw_boot_handoff_build(b, TFW_CRYPTO_SOFTWARE, g_cdi, g_meas, 7u, TFW_RESET_WATCHDOG);
    memcpy(tfw_mock_handoff(), b, TFW_BOOT_HANDOFF_LEN);
    tfw_boot_handoff_init();

    TEST_ASSERT_NOT_NULL(tfw_boot_handoff_tier());
    TEST_ASSERT_EQUAL_UINT8(TFW_CRYPTO_SOFTWARE, *tfw_boot_handoff_tier());
    TEST_ASSERT_NOT_NULL(tfw_boot_handoff_measurement());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_meas, tfw_boot_handoff_measurement(), 32);
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_handoff_reset_cause(&cause));
    TEST_ASSERT_EQUAL_UINT8(TFW_RESET_WATCHDOG, cause);

    memset(out, 0xA5, sizeof out);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_boot_handoff_take_cdi(out));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xA5, out, sizeof out);

    for (i = 0u; i < TFW_BOOT_HANDOFF_LEN; i++) {
        TEST_ASSERT_EQUAL_HEX8(0u, tfw_mock_handoff()[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_handoff_cdi_none_has_no_store);
    RUN_TEST(test_handoff_cdi_none_reads_the_record_but_offers_no_cdi);
    return UNITY_END();
}
