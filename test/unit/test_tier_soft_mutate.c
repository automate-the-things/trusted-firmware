/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Mutation tests for tfwsim's software tier (tools/tfwsim/tier_soft.c, #163).
 * The tier's one option is --uds; unset, it seeds nothing: the software
 * provider holds no key and the device it stands in for starts erased. Each
 * test kills a fault that would make `tfwsim` differ from that device or from
 * its usage line:
 * an option consumed (main.c would skip the next argument, or -- answering -1
 * -- exit with nothing printed), an option advertised it does not take, and
 * any state written into the freshly reset mock before startup.
 */
#include <string.h>
#include "unity.h"
#include "hal_mock.h"
#include "tfw/boot.h"
#include "tfw/hal.h"
#include "tier.h"

void setUp(void) { tfw_mock_reset(); }
void tearDown(void) {}

/* Mutants: tfwsim_tier_option returning 1, 2 or -1. The element tier's own
 * options and tfwsim's shared ones are each unknown here, alone and with a
 * value after them, and the arguments are left as they were. */
static void test_no_option_is_consumed(void)
{
    static const char *const names[] = {
        "--provision-element", "--no-element", "--eeprom", "--eeprom-bin",
        "--image-hash", "--pty", "--eth", "-", "",
    };
    char  value[] = "00";
    char  name[32];
    char *argv[3];
    size_t i;

    for (i = 0u; i < sizeof names / sizeof names[0]; i++) {
        strcpy(name, names[i]);
        argv[0] = name;
        argv[1] = value;
        argv[2] = NULL;
        TEST_ASSERT_EQUAL_INT(0, tfwsim_tier_option(1, argv));
        TEST_ASSERT_EQUAL_INT(0, tfwsim_tier_option(2, argv));
        TEST_ASSERT_EQUAL_STRING(names[i], argv[0]);
        TEST_ASSERT_EQUAL_PTR(value, argv[1]);
        TEST_ASSERT_EQUAL_STRING("00", argv[1]);
    }
}

/* Mutant: a usage string naming other options (or NULL, which main.c's "%s"
 * would crash on). The usage line advertises exactly what the tier takes:
 * the soft root's UDS. */
static void test_the_usage_names_the_uds_option(void)
{
    const char *u = tfwsim_tier_usage();

    TEST_ASSERT_NOT_NULL(u);
    TEST_ASSERT_EQUAL_STRING(" [--uds HEX64]", u);
}

/* Mutants: a seed that provisions the EEPROM, lays a handoff block (which
 * would change the reset cause the firmware reads) or writes through the
 * HAL. The mock reads exactly as tfw_mock_reset left it. */
static void test_the_seed_leaves_the_reset_device_as_it_was(void)
{
    static uint8_t ee[0x10000];
    uint8_t  ho[TFW_BOOT_HANDOFF_LEN];
    size_t   ee_n = tfw_mock_eeprom_size();
    uint16_t lo = 0u, hi = 0u;

    TEST_ASSERT_TRUE(ee_n <= sizeof ee);
    memcpy(ee, tfw_mock_eeprom(), ee_n);
    memcpy(ho, tfw_mock_handoff(), sizeof ho);

    tfwsim_tier_seed();

    TEST_ASSERT_EQUAL_MEMORY(ee, tfw_mock_eeprom(), ee_n);
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFFu, tfw_mock_eeprom(), ee_n);
    TEST_ASSERT_EQUAL_MEMORY(ho, tfw_mock_handoff(), sizeof ho);
    TEST_ASSERT_EACH_EQUAL_HEX8(0x00u, tfw_mock_handoff(), sizeof ho);
    TEST_ASSERT_EQUAL_size_t(0u, tfw_mock_eeprom_written(&lo, &hi));
    TEST_ASSERT_EQUAL_INT(TFW_RESET_POWER_ON, tfw_hal_reset_cause());
    TEST_ASSERT_EQUAL_UINT(0u, tfw_mock_reset_count());
    TEST_ASSERT_EQUAL_size_t(0u, tfw_mock_tx_pending());
}

/* A second seed is the first: the tier holds no state across calls. */
static void test_a_second_seed_is_the_first(void)
{
    tfwsim_tier_seed();
    tfwsim_tier_seed();
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFFu, tfw_mock_eeprom(), tfw_mock_eeprom_size());
    TEST_ASSERT_EACH_EQUAL_HEX8(0x00u, tfw_mock_handoff(), TFW_BOOT_HANDOFF_LEN);
}

/* --uds: 64 hex characters, any case, or nothing is taken. */
static int uds_option(char *hex, int argc)
{
    char  opt[] = "--uds";
    char *argv[] = { opt, hex };

    return tfwsim_tier_option(argc, argv);
}

static void test_a_uds_without_its_value_fails(void)
{
    char hex[] = "";

    TEST_ASSERT_EQUAL_INT(-1, uds_option(hex, 1));
}

static void test_a_uds_of_the_wrong_length_fails(void)
{
    char short_hex[] = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeef";
    char long_hex[]  = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff0";

    TEST_ASSERT_EQUAL_INT(-1, uds_option(short_hex, 2));
    TEST_ASSERT_EQUAL_INT(-1, uds_option(long_hex, 2));
}

static void test_a_uds_with_a_non_hex_character_fails(void)
{
    char bad_hi[] = "g0112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    char bad_lo[] = "0g112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    char bad_end[] = "00112233445566778899aabbccddeeff00112233445566778899aabbccddee:f";

    TEST_ASSERT_EQUAL_INT(-1, uds_option(bad_hi, 2));
    TEST_ASSERT_EQUAL_INT(-1, uds_option(bad_lo, 2));
    TEST_ASSERT_EQUAL_INT(-1, uds_option(bad_end, 2));
}

/* Last: a good --uds stays set for the rest of the process. */
static void test_a_uds_in_any_case_is_taken_and_seeds_the_device(void)
{
    char hex[] = "00112233445566778899aAbBcCdDeEfF00112233445566778899AABBCCDDEEFF";
    static uint8_t ee[0x10000];
    uint8_t ho[TFW_BOOT_HANDOFF_LEN];
    size_t  ee_n = tfw_mock_eeprom_size();

    TEST_ASSERT_TRUE(ee_n <= sizeof ee);
    TEST_ASSERT_EQUAL_INT(2, uds_option(hex, 2));
    memcpy(ee, tfw_mock_eeprom(), ee_n);
    memcpy(ho, tfw_mock_handoff(), sizeof ho);

    tfwsim_tier_seed();

    TEST_ASSERT_TRUE(memcmp(ee, tfw_mock_eeprom(), ee_n) != 0 ||
                     memcmp(ho, tfw_mock_handoff(), sizeof ho) != 0);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_option_is_consumed);
    RUN_TEST(test_the_usage_names_the_uds_option);
    RUN_TEST(test_the_seed_leaves_the_reset_device_as_it_was);
    RUN_TEST(test_a_second_seed_is_the_first);
    RUN_TEST(test_a_uds_without_its_value_fails);
    RUN_TEST(test_a_uds_of_the_wrong_length_fails);
    RUN_TEST(test_a_uds_with_a_non_hex_character_fails);
    RUN_TEST(test_a_uds_in_any_case_is_taken_and_seeds_the_device);
    return UNITY_END();
}
