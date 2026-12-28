/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * mps2-an505's memory map under TF-M (#608 slice 9c, ruling 109).
 *
 * Built twice from this one source (mk/host.mk): test_mps2_map_ns with
 * TFW_MPS2_TFM_NS, as make tfm-ns-image builds the board, and test_mps2_map_s
 * without it, the Secure build. The Non-secure build must put TIMER0, the
 * application region, the platform block and the image store in memory TF-M
 * gives the Non-secure world; the Secure build must keep the map it had.
 *
 * The Non-secure ranges are TF-M v2.3.1's, platform/ext/target/arm/mps2/an521:
 *   flash_layout.h      NS_ROM_ALIAS_BASE 0x00000000, NS_RAM_ALIAS_BASE
 *                       0x28000000, TOTAL_RAM_SIZE 0x200000,
 *                       FLASH_NS_PARTITION_SIZE 0x80000
 *   region_defs.h       NS_DATA_START NS_RAM_ALIAS(TOTAL_RAM_SIZE / 2),
 *                       NS_DATA_SIZE TOTAL_RAM_SIZE / 2: 0x28100000..0x281FFFFF;
 *                       NS_CODE_START NS_ROM_ALIAS(NS_IMAGE_PRIMARY_PARTITION_
 *                       OFFSET + BL2_HEADER_SIZE), 0x180400 in this build
 *   platform_retarget.h CMSDK_TIMER0_BASE_NS 0x40000000 (and _S 0x50000000)
 *   target_cfg.c        mpc_init_cfg opens NS_DATA on the SRAM2 MPC and the
 *                       NS partition on the SRAM1 MPC; the SRAM3 MPC, from
 *                       0x28200000, stays Secure; APB PPC 0 opens TIMER0
 */
#include "unity.h"

#include "board_profile.h"

/* TF-M's an521 numbers, written out here rather than taken from the profile. */
#define TFM_NS_DATA_START 0x28100000uL
#define TFM_NS_DATA_LIMIT 0x281FFFFFuL
#define TFM_NS_ROM_ALIAS_BASE 0x00000000uL
#define TFM_NS_PARTITION_SIZE 0x00080000uL
#define TFM_TIMER0_BASE_NS 0x40000000uL

void setUp(void) {}
void tearDown(void) {}

#if defined(TFW_MPS2_TFM_NS)

static int in_ns_data(unsigned long base, unsigned long size)
{
    return base >= TFM_NS_DATA_START && size > 0u && base + size - 1u <= TFM_NS_DATA_LIMIT;
}

static void test_timer0_is_the_non_secure_alias(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFM_TIMER0_BASE_NS, TFW_MPS2_TIMER0_BASE);
}

static void test_app_region_is_tf_m_ns_code_start(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_MPS2_TFM_NS_CODE_START, TFW_APP_REGION_BASE);
    TEST_ASSERT_EQUAL_HEX32(TFW_APP_REGION_BASE, TFW_CM_LOAD_APP_AT);
    /* Inside the image's NS slot on the NS code alias, below the Secure
     * code alias at 0x10000000. */
    TEST_ASSERT_TRUE(TFW_APP_REGION_BASE >= TFM_NS_ROM_ALIAS_BASE);
    TEST_ASSERT_TRUE(TFW_APP_REGION_SIZE <= TFM_NS_PARTITION_SIZE);
    TEST_ASSERT_TRUE(TFW_APP_REGION_BASE + TFW_APP_REGION_SIZE <= 0x10000000uL);
}

static void test_platform_block_is_in_ns_data(void)
{
    TEST_ASSERT_TRUE(in_ns_data(TFW_CM_PLATFORM_BASE, TFW_CM_PLATFORM_SIZE));
    TEST_ASSERT_EQUAL_HEX32(0x281FF000uL, TFW_CM_PLATFORM_BASE);
    TEST_ASSERT_EQUAL_HEX32(TFW_CM_PLATFORM_BASE, TFW_CM_LOAD_PLATFORM_AT);
}

static void test_store_is_in_ns_data_below_the_block(void)
{
    TEST_ASSERT_TRUE(in_ns_data(TFW_OTA_STORE_MEM_BASE, TFW_OTA_STORE_MEM_SIZE));
    TEST_ASSERT_EQUAL_HEX32(TFW_CM_PLATFORM_BASE, TFW_OTA_STORE_MEM_BASE + TFW_OTA_STORE_MEM_SIZE);
    /* profile.mk's RAM_END stops the image's RAM below the store. */
    TEST_ASSERT_EQUAL_HEX32(TFM_NS_DATA_LIMIT + 1u - 0x43000uL, TFW_OTA_STORE_MEM_BASE);
}

#else

static void test_secure_map_is_unchanged(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x50000000uL, TFW_MPS2_TIMER0_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x38000000uL, TFW_APP_REGION_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x38000000uL, TFW_CM_LOAD_APP_AT);
    TEST_ASSERT_EQUAL_HEX32(0x383FF000uL, TFW_CM_PLATFORM_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x383FF000uL, TFW_CM_LOAD_PLATFORM_AT);
    TEST_ASSERT_EQUAL_HEX32(0x38200000uL, TFW_OTA_STORE_MEM_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x00042000uL, TFW_OTA_STORE_MEM_SIZE);
}

#endif

#if defined(TFW_MPS2_TFM_NS)

/* The IoT Kit's Secure aliases set address bit 28 (0x1xxxxxxx code,
 * 0x3xxxxxxx RAM, 0x5xxxxxxx peripherals); none of the four may carry it. */
static int is_secure_alias(unsigned long addr)
{
    return (addr & 0x10000000uL) != 0u;
}

static void test_the_four_are_upstream_non_secure_values(void)
{
    /* platform_retarget.h CMSDK_TIMER0_BASE_NS */
    TEST_ASSERT_EQUAL_HEX32(0x40000000uL, TFW_MPS2_TIMER0_BASE);
    /* region_defs.h NS_CODE_START, 0x180400 in this build (mk/host.mk) */
    TEST_ASSERT_EQUAL_HEX32(0x00180400uL, TFW_APP_REGION_BASE);
    /* region_defs.h NS_DATA_START + NS_DATA_SIZE, less the 4 KiB block */
    TEST_ASSERT_EQUAL_HEX32(0x281FF000uL, TFW_CM_PLATFORM_BASE);
    /* the 0x42000-byte store just below it */
    TEST_ASSERT_EQUAL_HEX32(0x281BD000uL, TFW_OTA_STORE_MEM_BASE);

    TEST_ASSERT_FALSE(is_secure_alias(TFW_MPS2_TIMER0_BASE));
    TEST_ASSERT_FALSE(is_secure_alias(TFW_APP_REGION_BASE));
    TEST_ASSERT_FALSE(is_secure_alias(TFW_APP_REGION_BASE + TFW_APP_REGION_SIZE - 1u));
    TEST_ASSERT_FALSE(is_secure_alias(TFW_CM_LOAD_APP_AT));
    TEST_ASSERT_FALSE(is_secure_alias(TFW_CM_PLATFORM_BASE));
    TEST_ASSERT_FALSE(is_secure_alias(TFW_CM_LOAD_PLATFORM_AT));
    TEST_ASSERT_FALSE(is_secure_alias(TFW_OTA_STORE_MEM_BASE));
    TEST_ASSERT_FALSE(is_secure_alias(TFW_OTA_STORE_MEM_BASE + TFW_OTA_STORE_MEM_SIZE - 1u));
}

#endif

int main(void)
{
    UNITY_BEGIN();
#if defined(TFW_MPS2_TFM_NS)
    RUN_TEST(test_timer0_is_the_non_secure_alias);
    RUN_TEST(test_app_region_is_tf_m_ns_code_start);
    RUN_TEST(test_platform_block_is_in_ns_data);
    RUN_TEST(test_store_is_in_ns_data_below_the_block);
    RUN_TEST(test_the_four_are_upstream_non_secure_values);
#else
    RUN_TEST(test_secure_map_is_unchanged);
#endif
    return UNITY_END();
}
