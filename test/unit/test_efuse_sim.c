/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host eFuse simulation (test/mock/esp32/efuse_sim.c, #618 slice 11,
 * owner ruling 1881): the fuse rules every later test leans on. A bit is
 * written once and only ORs in; the secure version is unary; a burn past a
 * field's width is refused; a write-disable bit refuses every later burn of
 * its field; a refused burn changes nothing.
 */
#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "efuse_sim.h"

void setUp(void)
{
    efuse_sim_reset();
}

void tearDown(void) {}

static const esp_efuse_desc_t  USER_NIBBLE_D = {EFUSE_BLK_KEY5, 0, 4, EFUSE_SIM_WR_DIS_KEY0 + 5};
static const esp_efuse_desc_t *USER_NIBBLE[] = {&USER_NIBBLE_D, NULL};

static uint8_t read_nibble(void)
{
    uint8_t v = 0xffu;
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(USER_NIBBLE, &v, 4));
    return v;
}

static void test_a_fresh_part_reads_all_zero(void)
{
    uint8_t key[32];
    size_t  cnt = 99;

    TEST_ASSERT_EQUAL_HEX8(0, read_nibble());
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_cnt(ESP_EFUSE_SECURE_VERSION, &cnt));
    TEST_ASSERT_EQUAL_UINT(0, cnt);
    TEST_ASSERT_EQUAL_UINT32(0, esp_efuse_read_secure_version());
    memset(key, 0xa5, sizeof key);
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_KEY0, key, 256));
    for (size_t i = 0; i < sizeof key; i++) {
        TEST_ASSERT_EQUAL_HEX8(0, key[i]);
    }
}

static void test_bits_only_or_in(void)
{
    uint8_t v = 0x5u;

    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(USER_NIBBLE, &v, 4));
    TEST_ASSERT_EQUAL_HEX8(0x5, read_nibble());
    /* A zero in the source clears nothing; the new one ORs in. */
    v = 0x2u;
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(USER_NIBBLE, &v, 4));
    TEST_ASSERT_EQUAL_HEX8(0x7, read_nibble());
    v = 0x0u;
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(USER_NIBBLE, &v, 4));
    TEST_ASSERT_EQUAL_HEX8(0x7, read_nibble());
}

static void test_a_one_never_returns_to_zero(void)
{
    uint8_t v = 0x1u;

    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(USER_NIBBLE, &v, 4));
    /* Burning a bit that is already 1 is refused, and the field is unchanged. */
    v = 0x3u;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_EFUSE_REPEATED_PROG, esp_efuse_write_field_blob(USER_NIBBLE, &v, 4));
    TEST_ASSERT_EQUAL_HEX8(0x1, read_nibble());
    efuse_sim_reset();
    TEST_ASSERT_EQUAL_HEX8(0x0, read_nibble());
}

static void test_the_secure_version_is_unary(void)
{
    uint16_t raw = 0;

    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(1));
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_SECURE_VERSION, &raw, 16));
    TEST_ASSERT_EQUAL_HEX16(0x0001, raw);
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(3));
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_SECURE_VERSION, &raw, 16));
    TEST_ASSERT_EQUAL_HEX16(0x0007, raw);
    TEST_ASSERT_EQUAL_UINT32(3, esp_efuse_read_secure_version());
    /* Each count advance sets the next bit up. */
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_cnt(ESP_EFUSE_SECURE_VERSION, 1));
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_SECURE_VERSION, &raw, 16));
    TEST_ASSERT_EQUAL_HEX16(0x000f, raw);
    TEST_ASSERT_EQUAL_UINT32(4, esp_efuse_read_secure_version());
}

static void test_the_secure_version_never_goes_back(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(5));
    /* A lower or equal version is no advance: nothing burned, still 5. */
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(2));
    TEST_ASSERT_EQUAL_UINT32(5, esp_efuse_read_secure_version());
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(5));
    TEST_ASSERT_EQUAL_UINT32(5, esp_efuse_read_secure_version());
    TEST_ASSERT_TRUE(esp_efuse_check_secure_version(5));
    TEST_ASSERT_TRUE(esp_efuse_check_secure_version(6));
    TEST_ASSERT_FALSE(esp_efuse_check_secure_version(4));
}

static void test_a_burn_past_the_width_is_refused(void)
{
    uint8_t v[2] = {0x01u, 0x00u};

    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, esp_efuse_write_field_blob(USER_NIBBLE, v, 5));
    TEST_ASSERT_EQUAL_HEX8(0, read_nibble());
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(EFUSE_SIM_SECURE_VERSION_BITS - 1u));
    /* Two more where one bit is left: refused whole, not burned to the top. */
    TEST_ASSERT_EQUAL_INT(ESP_ERR_EFUSE_CNT_IS_FULL, esp_efuse_write_field_cnt(ESP_EFUSE_SECURE_VERSION, 2));
    TEST_ASSERT_EQUAL_UINT32(EFUSE_SIM_SECURE_VERSION_BITS - 1u, esp_efuse_read_secure_version());
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG,
                          esp_efuse_update_secure_version(EFUSE_SIM_SECURE_VERSION_BITS + 1u));
    TEST_ASSERT_EQUAL_UINT32(EFUSE_SIM_SECURE_VERSION_BITS - 1u, esp_efuse_read_secure_version());
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(EFUSE_SIM_SECURE_VERSION_BITS));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_EFUSE_CNT_IS_FULL, esp_efuse_write_field_cnt(ESP_EFUSE_SECURE_VERSION, 1));
    TEST_ASSERT_EQUAL_UINT32(EFUSE_SIM_SECURE_VERSION_BITS, esp_efuse_read_secure_version());
}

static void test_a_write_disable_bit_refuses_later_burns(void)
{
    uint8_t v = 0x1u;

    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_update_secure_version(2));
    TEST_ASSERT_EQUAL_INT(ESP_OK, efuse_sim_write_disable(EFUSE_SIM_WR_DIS_SECURE_VERSION));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_EFUSE, esp_efuse_update_secure_version(3));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_EFUSE, esp_efuse_write_field_cnt(ESP_EFUSE_SECURE_VERSION, 1));
    TEST_ASSERT_EQUAL_UINT32(2, esp_efuse_read_secure_version());
    /* Only that field: another field burns as before. */
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(USER_NIBBLE, &v, 4));
    TEST_ASSERT_EQUAL_INT(ESP_OK, efuse_sim_write_disable(EFUSE_SIM_WR_DIS_KEY0 + 5));
    v = 0x2u;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_EFUSE, esp_efuse_write_field_blob(USER_NIBBLE, &v, 4));
    TEST_ASSERT_EQUAL_HEX8(0x1, read_nibble());
}

static void test_a_refused_burn_leaves_the_field_unchanged(void)
{
    uint8_t key[32];
    uint8_t back[32];

    memset(key, 0x3c, sizeof key);
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(ESP_EFUSE_KEY0, key, 256));
    /* One new bit and one already burned: refused whole, the new bit not set. */
    key[0] = 0x3cu | 0x40u;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_EFUSE_REPEATED_PROG, esp_efuse_write_field_blob(ESP_EFUSE_KEY0, key, 8));
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_KEY0, back, 256));
    TEST_ASSERT_EQUAL_HEX8(0x3c, back[0]);
    for (size_t i = 1; i < sizeof back; i++) {
        TEST_ASSERT_EQUAL_HEX8(0x3c, back[i]);
    }
}

static void test_a_field_burn_with_no_field_is_refused(void)
{
    uint8_t v = 1;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, esp_efuse_write_field_blob(NULL, &v, 1));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, esp_efuse_write_field_blob(USER_NIBBLE, NULL, 1));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, esp_efuse_write_field_cnt(ESP_EFUSE_SECURE_VERSION, 0));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, esp_efuse_read_field_blob(USER_NIBBLE, &v, 9));
}

static void test_a_key_burn_protects_its_block(void)
{
    uint8_t           key[32];
    esp_efuse_block_t blk = EFUSE_BLK0;

    memset(key, 0x11, sizeof key);
    TEST_ASSERT_EQUAL_INT(EFUSE_BLK_KEY0, esp_efuse_find_unused_key_block());
    TEST_ASSERT_FALSE(esp_efuse_find_purpose(ESP_EFUSE_KEY_PURPOSE_HMAC_UP, &blk));
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_key(EFUSE_BLK_KEY0, ESP_EFUSE_KEY_PURPOSE_HMAC_UP, key, 32));
    TEST_ASSERT_TRUE(esp_efuse_find_purpose(ESP_EFUSE_KEY_PURPOSE_HMAC_UP, &blk));
    TEST_ASSERT_EQUAL_INT(EFUSE_BLK_KEY0, blk);
    TEST_ASSERT_TRUE(esp_efuse_get_key_dis_read(EFUSE_BLK_KEY0));
    TEST_ASSERT_TRUE(esp_efuse_get_key_dis_write(EFUSE_BLK_KEY0));
    TEST_ASSERT_FALSE(esp_efuse_get_key_dis_write(EFUSE_BLK_KEY1));
    TEST_ASSERT_EQUAL_INT(EFUSE_BLK_KEY1, esp_efuse_find_unused_key_block());
    /* The block is used: a second key there is refused. */
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE,
                          esp_efuse_write_key(EFUSE_BLK_KEY0, ESP_EFUSE_KEY_PURPOSE_HMAC_UP, key, 32));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG,
                          esp_efuse_write_key(EFUSE_BLK_KEY_MAX, ESP_EFUSE_KEY_PURPOSE_HMAC_UP, key, 32));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG,
                          esp_efuse_write_key(EFUSE_BLK_KEY1, ESP_EFUSE_KEY_PURPOSE_HMAC_UP, key, 33));
}

static void test_every_key_block_used_leaves_none_unused(void)
{
    uint8_t key[32];

    memset(key, 0x22, sizeof key);
    for (int b = EFUSE_BLK_KEY0; b < EFUSE_BLK_KEY_MAX; b++) {
        TEST_ASSERT_EQUAL_INT(b, esp_efuse_find_unused_key_block());
        TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_key((esp_efuse_block_t)b, ESP_EFUSE_KEY_PURPOSE_USER, key, 32));
    }
    TEST_ASSERT_EQUAL_INT(EFUSE_BLK_KEY_MAX, esp_efuse_find_unused_key_block());
}

/* Every bit position of a source byte burns alone, bit 7 included: the
 * blob burn reads each source bit unsigned and LSB first. */
static void test_each_source_bit_burns_only_its_own_bit(void)
{
    uint8_t key[32];
    uint8_t back[32];

    memset(key, 0, sizeof key);
    for (unsigned i = 0; i < 8u; i++) {
        key[i] = (uint8_t)(1u << i);
    }
    key[31] = 0x80u;
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(ESP_EFUSE_KEY0, key, 256));
    memset(back, 0xA5, sizeof back);
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_KEY0, back, 256));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(key, back, sizeof key);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_fresh_part_reads_all_zero);
    RUN_TEST(test_bits_only_or_in);
    RUN_TEST(test_a_one_never_returns_to_zero);
    RUN_TEST(test_the_secure_version_is_unary);
    RUN_TEST(test_the_secure_version_never_goes_back);
    RUN_TEST(test_a_burn_past_the_width_is_refused);
    RUN_TEST(test_a_write_disable_bit_refuses_later_burns);
    RUN_TEST(test_a_refused_burn_leaves_the_field_unchanged);
    RUN_TEST(test_a_field_burn_with_no_field_is_refused);
    RUN_TEST(test_a_key_burn_protects_its_block);
    RUN_TEST(test_every_key_block_used_leaves_none_unused);
    RUN_TEST(test_each_source_bit_burns_only_its_own_bit);
    return UNITY_END();
}
