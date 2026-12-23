/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H573I-DK's flash map under TF-M (#608 slice 9).
 *
 * Built twice from this one source (mk/host.mk), as test_mps2_tfm_ns_map.c
 * is for mps2-an505: test_stm32h5_map_ns with TFW_H5_TFM_NS and the code
 * region profile.mk passes from make tfm-ns-image, and test_stm32h5_map_s
 * without them, the bare-metal build. The TF-M build must put the
 * application region, the platform block and the user EEPROM sector in
 * flash TF-M leaves to the Non-secure world, none overlapping another; the
 * bare-metal build must keep the map it had.
 *
 * The Non-secure ranges are TF-M v2.3.1's,
 * platform/ext/target/stm/stm32h573i_dk/include/flash_layout.h, on the
 * Non-secure flash alias 0x08000000:
 *   0x00000 .. 0x37FFF  scratch, BL2, its counters, OTP, NV counters, PS, ITS
 *   0x38000 .. 0x87FFF  Secure image primary slot (FLASH_S_PARTITION_SIZE)
 *   0x88000 .. 0x117FFF Non-secure image primary slot (FLASH_NS_PARTITION_SIZE
 *                       0x90000); BL2's 0x400-byte header first, so
 *                       NS_CODE_START is 0x08088400
 *   0x118000 .. 0x167FFF Secure image secondary slot
 *   0x168000 .. 0x1F7FFF Non-secure image secondary slot
 *   0x1F8000 .. 0x1FFFFF Non-secure free data (32 KiB)
 */
#include "unity.h"

#include "board_profile.h"

/* TF-M's numbers, written out here rather than taken from the profile. */
#define TFM_NS_SLOT_START 0x08088000uL
#define TFM_NS_SLOT_LIMIT 0x08117FFFuL
#define TFM_NS_FREE_START 0x081F8000uL
#define TFM_NS_FREE_LIMIT 0x081FFFFFuL

void setUp(void) {}
void tearDown(void) {}

static int overlap(unsigned long a, unsigned long a_size, unsigned long b, unsigned long b_size)
{
    return a < b + b_size && b < a + a_size;
}

static void test_regions_do_not_overlap(void)
{
    TEST_ASSERT_FALSE(overlap(TFW_APP_REGION_BASE, TFW_APP_REGION_SIZE,
                              TFW_CM_PLATFORM_BASE, TFW_CM_PLATFORM_SIZE));
    TEST_ASSERT_FALSE(overlap(TFW_APP_REGION_BASE, TFW_APP_REGION_SIZE,
                              TFW_CM_USER_EE_BASE, TFW_CM_USER_EE_SIZE));
    TEST_ASSERT_FALSE(overlap(TFW_CM_PLATFORM_BASE, TFW_CM_PLATFORM_SIZE,
                              TFW_CM_USER_EE_BASE, TFW_CM_USER_EE_SIZE));
}

#if defined(TFW_H5_TFM_NS)

static int inside(unsigned long base, unsigned long size, unsigned long lo, unsigned long hi)
{
    return size > 0u && base >= lo && base + size - 1u <= hi;
}

static void test_app_region_is_tf_m_ns_code(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_TFM_NS_CODE_START, TFW_APP_REGION_BASE);
    /* Inside the code region make tfm-ns-image passed, and that region
     * inside TF-M's Non-secure primary slot, after BL2's header. */
    TEST_ASSERT_TRUE(inside(TFW_APP_REGION_BASE, TFW_APP_REGION_SIZE, TFW_H5_TFM_NS_CODE_START,
                            TFW_H5_TFM_NS_CODE_START + TFW_H5_TFM_NS_CODE_SIZE - 1u));
    TEST_ASSERT_TRUE(inside(TFW_H5_TFM_NS_CODE_START, TFW_H5_TFM_NS_CODE_SIZE,
                            TFM_NS_SLOT_START + 0x400uL, TFM_NS_SLOT_LIMIT));
}

static void test_platform_block_is_in_ns_free_data(void)
{
    TEST_ASSERT_TRUE(inside(TFW_CM_PLATFORM_BASE, TFW_CM_PLATFORM_SIZE, TFM_NS_FREE_START, TFM_NS_FREE_LIMIT));
    TEST_ASSERT_EQUAL_HEX32(0x081FC000uL, TFW_CM_PLATFORM_BASE);
}

static void test_user_ee_is_in_ns_free_data(void)
{
    TEST_ASSERT_TRUE(inside(TFW_CM_USER_EE_BASE, TFW_CM_USER_EE_SIZE, TFM_NS_FREE_START, TFM_NS_FREE_LIMIT));
}

#else

static void test_bare_metal_map_is_unchanged(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x08000000uL, TFW_BOOT_REGION_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x08008000uL, TFW_APP_REGION_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x00020000uL, TFW_APP_REGION_SIZE);
    TEST_ASSERT_EQUAL_HEX32(0x080FE000uL, TFW_CM_PLATFORM_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x081FE000uL, TFW_CM_USER_EE_BASE);
}

#endif

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_regions_do_not_overlap);
#if defined(TFW_H5_TFM_NS)
    RUN_TEST(test_app_region_is_tf_m_ns_code);
    RUN_TEST(test_platform_block_is_in_ns_free_data);
    RUN_TEST(test_user_ee_is_in_ns_free_data);
#else
    RUN_TEST(test_bare_metal_map_is_unchanged);
#endif
    return UNITY_END();
}
