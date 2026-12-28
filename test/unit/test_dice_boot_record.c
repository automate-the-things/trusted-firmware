/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * MCUboot's measurements as TF-M's Measured Boot service returns them (#1555):
 * a slot's value is taken only when the slot names the component asked for and
 * holds a whole SHA-256. A refused slot leaves the output as it was.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "../../src/tz/tfm/dice_boot_record.h"

/* A SHA-256's length, as a literal: a changed define fails. */
#define VALUE_LEN 32u
#define UNTOUCHED 0xEEu

/* The service's largest value is a SHA-512's 64 bytes. */
static uint8_t secure_value[64];
static uint8_t non_secure_value[64];
static uint8_t out[VALUE_LEN];

void setUp(void)
{
    for (size_t i = 0; i < sizeof secure_value; i++) {
        secure_value[i]     = (uint8_t)i;
        non_secure_value[i] = (uint8_t)(0x80u + i);
    }
    memset(out, UNTOUCHED, sizeof out);
}
void tearDown(void) {}

static tfw_dice_boot_record_t record(const char *name, const uint8_t *value, size_t value_len)
{
    tfw_dice_boot_record_t rec = { (const uint8_t *)name, strlen(name), value, value_len };

    return rec;
}

static void assert_refused(const tfw_dice_boot_record_t *rec, const char *component)
{
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, tfw_dice_boot_record_read(rec, component, out));
    TEST_ASSERT_EACH_EQUAL_UINT8(UNTOUCHED, out, sizeof out);
}

/* The names are literals here: they are TF-M's, so a changed define fails. */
static void test_the_secure_and_non_secure_measurements_are_read_by_component(void)
{
    tfw_dice_boot_record_t s  = record("RT_0", secure_value, VALUE_LEN);
    tfw_dice_boot_record_t ns = record("RT_1", non_secure_value, VALUE_LEN);

    assert_refused(&s, TFW_DICE_BOOT_RECORD_NS);
    assert_refused(&ns, TFW_DICE_BOOT_RECORD_S);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_boot_record_read(&s, TFW_DICE_BOOT_RECORD_S, out));
    TEST_ASSERT_EQUAL_MEMORY(secure_value, out, sizeof out);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_boot_record_read(&ns, TFW_DICE_BOOT_RECORD_NS, out));
    TEST_ASSERT_EQUAL_MEMORY(non_secure_value, out, sizeof out);
}

static void test_a_truncated_record_is_refused(void)
{
    for (size_t n = 0; n < VALUE_LEN; n++) {
        tfw_dice_boot_record_t rec = record(TFW_DICE_BOOT_RECORD_NS, non_secure_value, n);

        assert_refused(&rec, TFW_DICE_BOOT_RECORD_NS);
    }
}

/* A SHA-384 or SHA-512 slot is not cut down to 32 bytes. */
static void test_a_longer_value_is_refused(void)
{
    static const size_t lens[] = { VALUE_LEN + 1u, 48u, 64u };

    for (size_t i = 0; i < sizeof lens / sizeof lens[0]; i++) {
        tfw_dice_boot_record_t rec = record(TFW_DICE_BOOT_RECORD_NS, non_secure_value, lens[i]);

        assert_refused(&rec, TFW_DICE_BOOT_RECORD_NS);
    }
}

/* No name is what the service leaves on a slot it extended; part of a name,
 * or more than the name, is no name of ours either. */
static void test_a_record_without_a_component_is_refused(void)
{
    static const char *const names[] = { "", "RT_", "RT_10" };

    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        tfw_dice_boot_record_t rec = record(names[i], non_secure_value, VALUE_LEN);

        assert_refused(&rec, TFW_DICE_BOOT_RECORD_NS);
    }
}

/* Asking for no name does not find the slot that has none. */
static void test_an_empty_component_name_is_refused(void)
{
    tfw_dice_boot_record_t rec = record("", non_secure_value, VALUE_LEN);

    assert_refused(&rec, "");
}

/* The service gives a name's length and no NUL: what follows is not read. */
static void test_a_name_with_no_nul_after_it_is_read(void)
{
    tfw_dice_boot_record_t rec = record("RT_1X", non_secure_value, VALUE_LEN);

    rec.sw_type_len = 4;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_boot_record_read(&rec, TFW_DICE_BOOT_RECORD_NS, out));
    TEST_ASSERT_EQUAL_MEMORY(non_secure_value, out, sizeof out);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_secure_and_non_secure_measurements_are_read_by_component);
    RUN_TEST(test_a_truncated_record_is_refused);
    RUN_TEST(test_a_longer_value_is_refused);
    RUN_TEST(test_a_record_without_a_component_is_refused);
    RUN_TEST(test_an_empty_component_name_is_refused);
    RUN_TEST(test_a_name_with_no_nul_after_it_is_read);
    return UNITY_END();
}
