/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * src/hal/esp32/prov_uds.c's UDS burn over the host eFuse simulation tier
 * (#618 slice 11, owner ruling 1881), unchanged: the burn lands once, read-
 * and write-protected where layer 0 looks for it, and a second burn is
 * refused with the first UDS left as it was. The HMAC, RNG, ADC lock and
 * log are stand-ins here; every eFuse call is the simulation's.
 */
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "../mock/esp32/efuse_sim.h"
#include "bootloader_random.h"
#include "esp_hmac.h"
#include "esp_private/adc_share_hw_ctrl.h"
#include "esp_random.h"
#include "caps/provision_uds.h"

void mock_esp_log(char level, const char *tag, const char *fmt, ...)
{
    (void)level;
    (void)tag;
    (void)fmt;
}

const char *esp_err_to_name(esp_err_t code)
{
    (void)code;
    return "err";
}

esp_err_t adc_lock_try_acquire(adc_unit_t adc_unit)
{
    (void)adc_unit;
    return ESP_OK;
}

esp_err_t adc_lock_release(adc_unit_t adc_unit)
{
    (void)adc_unit;
    return ESP_OK;
}

void bootloader_random_enable(void) {}
void bootloader_random_disable(void) {}

void esp_fill_random(void *buf, size_t len)
{
    memset(buf, 0x5a, len);
}

static int hmac_key = -1;

esp_err_t esp_hmac_calculate(hmac_key_id_t key_id, const void *message, size_t message_len, uint8_t *hmac)
{
    (void)message;
    (void)message_len;
    hmac_key = (int)key_id;
    memset(hmac, 0, 32);
    return ESP_OK;
}

static const uint8_t UDS[32] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef, 0x10, 0x32, 0x54,
                                0x76, 0x98, 0xba, 0xdc, 0xfe, 0x0f, 0x1e, 0x2d, 0x3c, 0x4b, 0x5a,
                                0x69, 0x78, 0x87, 0x96, 0xa5, 0xb4, 0xc3, 0xd2, 0xe1, 0xf0};

void setUp(void)
{
    efuse_sim_reset();
    hmac_key = -1;
}

void tearDown(void) {}

static void read_key0(uint8_t out[32])
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_KEY0, out, 256));
}

static void test_the_burn_lands_once_protected(void)
{
    uint8_t key[32];
    uint8_t mac[32];

    TEST_ASSERT_FALSE(tfw_prov_uds_present());
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    TEST_ASSERT_TRUE(tfw_prov_uds_present());
    read_key0(key);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UDS, key, 32);
    TEST_ASSERT_TRUE(esp_efuse_get_key_dis_read(EFUSE_BLK_KEY0));
    TEST_ASSERT_TRUE(esp_efuse_get_key_dis_write(EFUSE_BLK_KEY0));
    /* The HMAC is keyed by the burned block. */
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_hmac((const uint8_t *)"m", 1, mac));
    TEST_ASSERT_EQUAL_INT(0, hmac_key);
}

static void test_a_second_burn_is_refused_and_the_first_uds_stays(void)
{
    uint8_t other[32];
    uint8_t key[32];

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    memset(other, 0xee, sizeof other);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_prov_uds_burn(other));
    read_key0(key);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UDS, key, 32);
    /* Layer 0 still finds the first block. */
    {
        esp_efuse_block_t blk = EFUSE_BLK0;
        TEST_ASSERT_TRUE(esp_efuse_find_purpose(ESP_EFUSE_KEY_PURPOSE_HMAC_UP, &blk));
        TEST_ASSERT_EQUAL_INT(EFUSE_BLK_KEY0, blk);
    }
    /* What the simulation shows: the HAL refuses only after the write, so a
     * second burn spends KEY1 (locked, unused). The capability guards it:
     * src/caps/provision_uds.c refuses before the burn when a UDS is present. */
    TEST_ASSERT_TRUE(esp_efuse_get_key_dis_write(EFUSE_BLK_KEY1));
    TEST_ASSERT_EQUAL_INT(EFUSE_BLK_KEY2, esp_efuse_find_unused_key_block());
}

static void test_a_burn_with_no_free_block_is_no_slot(void)
{
    uint8_t filler[32];

    memset(filler, 0x77, sizeof filler);
    for (int b = EFUSE_BLK_KEY0; b < EFUSE_BLK_KEY_MAX; b++) {
        TEST_ASSERT_EQUAL_INT(ESP_OK,
                              esp_efuse_write_key((esp_efuse_block_t)b, ESP_EFUSE_KEY_PURPOSE_USER, filler, 32));
    }
    TEST_ASSERT_EQUAL_INT(TFW_ERR_NO_SLOT, tfw_prov_uds_burn(UDS));
    TEST_ASSERT_FALSE(esp_efuse_find_purpose(ESP_EFUSE_KEY_PURPOSE_HMAC_UP, NULL));
}

static void test_a_write_disabled_key_block_is_skipped(void)
{
    esp_efuse_block_t blk = EFUSE_BLK0;

    /* KEY0 locked blank (a part someone protected): the burn takes KEY1. */
    TEST_ASSERT_EQUAL_INT(ESP_OK, efuse_sim_write_disable(EFUSE_SIM_WR_DIS_KEY0));
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    TEST_ASSERT_TRUE(esp_efuse_find_purpose(ESP_EFUSE_KEY_PURPOSE_HMAC_UP, &blk));
    TEST_ASSERT_EQUAL_INT(EFUSE_BLK_KEY1, blk);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_burn_lands_once_protected);
    RUN_TEST(test_a_second_burn_is_refused_and_the_first_uds_stays);
    RUN_TEST(test_a_burn_with_no_free_block_is_no_slot);
    RUN_TEST(test_a_write_disabled_key_block_is_skipped);
    return UNITY_END();
}
