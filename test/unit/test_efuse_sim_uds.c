/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * src/hal/esp32/prov_uds.c's UDS burn over the host eFuse simulation tier
 * (#618 slice 11, owner ruling 1881), unchanged: the burn lands once, read-
 * and write-protected where layer 0 looks for it, and a second burn is
 * refused with the first UDS left as it was. The RNG, ADC lock and log are
 * stand-ins here; every eFuse call is the simulation's, and the HMAC is
 * computed under the key block the simulation holds.
 *
 * Then the operator key's tag over the same part (slice 8,
 * docs/esp32-p4/architecture.md section 2.5): prov_bind.c's start and
 * src/caps/provision_uds.c write it, and the production provider,
 * crypto_hmac_p256.c, accepts it. The platform partition is a buffer.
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
#include "boot_platform.h"
#include "crypto/sha256.h"
#include "core/handoff.h"
#include "caps/provision.h"
#include "hal_esp32.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "uECC.h"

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
    uint8_t block[32];

    hmac_key = (int)key_id;
    TEST_ASSERT_EQUAL_INT(HMAC_KEY0, key_id);
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_read_field_blob(ESP_EFUSE_KEY0, block, 256));
    tfw_hmac_sha256(block, (uint8_t)sizeof block, message, (uint16_t)message_len, hmac);
    return ESP_OK;
}

/* tfw_plat, and how often it was written. */
static uint8_t      part[TFW_BOOT_EE_LEN];
static unsigned     part_writes;
static tfw_status_t part_write_st;
static uint8_t      handoff[TFW_BOOT_HANDOFF_LEN];

uint8_t *tfw_hal_handoff_block(void) { return handoff; }

tfw_status_t tfw_hal_nvm_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    TEST_ASSERT_TRUE((uint32_t)addr + len <= sizeof part);
    memcpy(buf, &part[addr], len);
    return TFW_OK;
}

tfw_status_t tfw_esp_part_write(const char *label, uint32_t off, const uint8_t *buf, uint32_t len)
{
    TEST_ASSERT_EQUAL_STRING("tfw_plat", label);
    TEST_ASSERT_TRUE(off + len <= sizeof part);
    part_writes++;
    if (part_write_st == TFW_OK) {
        memcpy(&part[off], buf, len);
    }
    return part_write_st;
}

static const uint8_t UDS[32] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef, 0x10, 0x32, 0x54,
                                0x76, 0x98, 0xba, 0xdc, 0xfe, 0x0f, 0x1e, 0x2d, 0x3c, 0x4b, 0x5a,
                                0x69, 0x78, 0x87, 0x96, 0xa5, 0xb4, 0xc3, 0xd2, 0xe1, 0xf0};

void setUp(void)
{
    efuse_sim_reset();
    hmac_key      = -1;
    part_writes   = 0u;
    part_write_st = TFW_OK;
    memset(part, 0xff, sizeof part);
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

/* KEY0 as a burn that failed part way leaves it: the UDS and its purpose are
 * in, neither protection is. */
static void burn_key0_without_protection(void)
{
    const uint8_t           purpose = (uint8_t)ESP_EFUSE_KEY_PURPOSE_HMAC_UP;
    const esp_efuse_desc_t  d       = {EFUSE_BLK0, 64, 4, EFUSE_SIM_WR_DIS_KEY_PURPOSE0};
    const esp_efuse_desc_t *field[] = {&d, NULL};

    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(ESP_EFUSE_KEY0, UDS, 256));
    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(field, &purpose, 4));
}

static void read_protect_key0(void)
{
    const uint8_t key0 = 1u;

    TEST_ASSERT_EQUAL_INT(ESP_OK, esp_efuse_write_field_blob(ESP_EFUSE_RD_DIS, &key0, 7));
}

/* The part holds a UDS, and PROV_PUBKEY, which recovery and --verify read,
 * gives no point for it: the key is never used. */
static void no_point(void)
{
    uint8_t pub[64];

    hmac_key = -1;
    TEST_ASSERT_TRUE(tfw_prov_uds_present());
    TEST_ASSERT_EQUAL_INT(TFW_ERR_CRYPTO, tfw_prov_pubkey(0u, pub));
    TEST_ASSERT_EQUAL_INT(-1, hmac_key);
}

static void test_a_uds_software_can_read_gives_no_point(void)
{
    uint8_t pub[64];

    burn_key0_without_protection();
    TEST_ASSERT_EQUAL_INT(ESP_OK, efuse_sim_write_disable(EFUSE_SIM_WR_DIS_KEY0));
    no_point();
    /* The missing bit was the only thing wrong. */
    read_protect_key0();
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_pubkey(0u, pub));
}

static void test_a_uds_software_can_rewrite_gives_no_point(void)
{
    uint8_t pub[64];

    burn_key0_without_protection();
    read_protect_key0();
    no_point();
    TEST_ASSERT_EQUAL_INT(ESP_OK, efuse_sim_write_disable(EFUSE_SIM_WR_DIS_KEY0));
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_pubkey(0u, pub));
}

/* ------------------------------------------------- the operator key's tag */
static uint8_t op_priv[32];
static uint8_t op_pub[TFW_BOOT_OPERATOR_PUBKEY_LEN];

/* An operator key pair of its own per `seed`. */
static void operator_key(uint8_t seed)
{
    memset(op_priv, 0, sizeof op_priv);
    op_priv[0]  = 0x11u;
    op_priv[31] = seed;
    TEST_ASSERT_TRUE(uECC_compute_public_key(op_priv, op_pub, uECC_secp256r1()));
}

/* The block as the baking tool leaves it: valid, the key in it, no tag. The
 * rest of the partition, and every byte the block does not define, is not
 * zero, so a write that touched them would show. */
static void bake(const uint8_t pub[TFW_BOOT_OPERATOR_PUBKEY_LEN])
{
    tfw_boot_platform_t plat;

    memset(part, 0xa5, sizeof part);
    memset(&part[TFW_BOOT_EE_O_OPERATOR_BIND], 0, TFW_BOOT_OPERATOR_BIND_LEN);
    memset(&plat, 0, sizeof plat);
    memset(plat.serial, 0x42, sizeof plat.serial);
    memcpy(plat.operator_pubkey, pub, sizeof plat.operator_pubkey);
    tfw_boot_platform_serialise(&plat, part);
}

/* The production image's start and its check of this operator's signature. */
static tfw_status_t operator_check(void)
{
    static const uint8_t digest[32] = {0x5a, 0x01, 0x02, 0x03};
    uint8_t              sig[64];

    memset(handoff, 0, sizeof handoff);
    tfw_boot_handoff_init();
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_crypto_init());
    TEST_ASSERT_TRUE(uECC_sign(op_priv, digest, sizeof digest, sig, uECC_secp256r1()));
    return tfw_crypto_verify_operator(digest, sig, op_pub);
}

static void test_a_start_binds_the_baked_key_and_the_operator_check_accepts_it(void)
{
    operator_key(1u);
    bake(op_pub);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    TEST_ASSERT_NOT_EQUAL(TFW_OK, operator_check());
    tfw_esp_prov_start();
    TEST_ASSERT_EQUAL_UINT(1u, part_writes);
    TEST_ASSERT_EQUAL_INT(TFW_OK, operator_check());
}

static void test_genkey_binds_the_key_with_no_second_start(void)
{
    uint8_t pub[64];

    operator_key(1u);
    bake(op_pub);
    tfw_esp_prov_start(); /* no UDS yet */
    TEST_ASSERT_EQUAL_UINT(0u, part_writes);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_genkey(0u, pub));
    TEST_ASSERT_EQUAL_UINT(1u, part_writes);
    TEST_ASSERT_EQUAL_INT(TFW_OK, operator_check());
}

static void test_a_second_start_writes_nothing(void)
{
    uint8_t before[sizeof part];

    operator_key(1u);
    bake(op_pub);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    tfw_esp_prov_start();
    memcpy(before, part, sizeof part);
    tfw_esp_prov_start();
    TEST_ASSERT_EQUAL_UINT(1u, part_writes);
    TEST_ASSERT_EQUAL_MEMORY(before, part, sizeof part);
}

/* The new key arrives beside the old key's tag, and in a block baked anew. */
static void test_a_rebaked_key_is_bound_again(void)
{
    uint8_t old_tag[TFW_BOOT_OPERATOR_BIND_LEN];
    uint8_t i;

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    for (i = 0u; i < 2u; i++) {
        operator_key(1u);
        bake(op_pub);
        tfw_esp_prov_start();
        memcpy(old_tag, &part[TFW_BOOT_EE_O_OPERATOR_BIND], sizeof old_tag);
        operator_key(2u);
        bake(op_pub);
        if (i == 1u) {
            memcpy(&part[TFW_BOOT_EE_O_OPERATOR_BIND], old_tag, sizeof old_tag);
            tfw_boot_wr_u16(&part[TFW_BOOT_EE_O_CRC], tfw_boot_platform_crc(part));
        }
        part_writes = 0u;
        TEST_ASSERT_NOT_EQUAL(TFW_OK, operator_check());
        tfw_esp_prov_start();
        TEST_ASSERT_EQUAL_UINT(1u, part_writes);
        TEST_ASSERT_EQUAL_INT(TFW_OK, operator_check());
    }
}

/* One bit wrong at any byte of the block, the CRC included: it stays as it
 * was found, and no CRC is made over it. An erased partition likewise. */
static void test_a_damaged_block_is_left_alone(void)
{
    uint8_t  before[sizeof part];
    unsigned i;

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    tfw_esp_prov_start();
    TEST_ASSERT_EQUAL_UINT(0u, part_writes);
    operator_key(1u);
    for (i = 0u; i < TFW_BOOT_EE_BLOCK_LEN; i++) {
        bake(op_pub);
        part[i] ^= 0x01u;
        memcpy(before, part, sizeof part);
        tfw_esp_prov_start();
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0u, part_writes, "a damaged block was written");
        TEST_ASSERT_EQUAL_MEMORY(before, part, sizeof part);
    }
}

static void test_a_block_with_no_operator_key_is_left_alone(void)
{
    static const uint8_t none[TFW_BOOT_OPERATOR_PUBKEY_LEN];
    uint8_t              before[sizeof part];
    uint8_t              last[TFW_BOOT_OPERATOR_PUBKEY_LEN] = {0};

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    bake(none);
    memcpy(before, part, sizeof part);
    hmac_key = -1;
    tfw_esp_prov_start();
    TEST_ASSERT_EQUAL_UINT(0u, part_writes);
    TEST_ASSERT_EQUAL_INT(-1, hmac_key);
    TEST_ASSERT_EQUAL_MEMORY(before, part, sizeof part);
    /* No key is all 64 bytes zero, not the first of them. */
    last[63] = 1u;
    bake(last);
    tfw_esp_prov_start();
    TEST_ASSERT_EQUAL_UINT(1u, part_writes);
}

static void test_only_the_tag_and_the_crc_change(void)
{
    uint8_t             before[sizeof part];
    tfw_boot_platform_t plat;
    unsigned            i;

    operator_key(1u);
    bake(op_pub);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    memcpy(before, part, sizeof part);
    tfw_esp_prov_start();
    TEST_ASSERT_EQUAL_UINT(1u, part_writes);
    for (i = 0u; i < sizeof part; i++) {
        if ((i >= 132u && i < 164u) || i == 190u || i == 191u) {
            continue;
        }
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(before[i], part[i], "a byte beside the tag and CRC changed");
    }
    /* The new CRC makes the block valid, which the operator check does not ask. */
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_boot_platform_parse(part, &plat));
    TEST_ASSERT_EQUAL_MEMORY(op_pub, plat.operator_pubkey, sizeof op_pub);
}

/* A start whose write fails goes on; the key stays unbound, and the next
 * start binds it. */
static void test_a_failed_write_is_tried_again_at_the_next_start(void)
{
    operator_key(1u);
    bake(op_pub);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_prov_uds_burn(UDS));
    part_write_st = TFW_ERR_INTERNAL;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_INTERNAL, tfw_prov_uds_bind_operator());
    tfw_esp_prov_start();
    TEST_ASSERT_NOT_EQUAL(TFW_OK, operator_check());
    part_write_st = TFW_OK;
    tfw_esp_prov_start();
    TEST_ASSERT_EQUAL_INT(TFW_OK, operator_check());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_start_binds_the_baked_key_and_the_operator_check_accepts_it);
    RUN_TEST(test_genkey_binds_the_key_with_no_second_start);
    RUN_TEST(test_a_second_start_writes_nothing);
    RUN_TEST(test_a_rebaked_key_is_bound_again);
    RUN_TEST(test_a_damaged_block_is_left_alone);
    RUN_TEST(test_a_block_with_no_operator_key_is_left_alone);
    RUN_TEST(test_only_the_tag_and_the_crc_change);
    RUN_TEST(test_a_failed_write_is_tried_again_at_the_next_start);
    RUN_TEST(test_the_burn_lands_once_protected);
    RUN_TEST(test_a_second_burn_is_refused_and_the_first_uds_stays);
    RUN_TEST(test_a_burn_with_no_free_block_is_no_slot);
    RUN_TEST(test_a_write_disabled_key_block_is_skipped);
    RUN_TEST(test_a_uds_software_can_read_gives_no_point);
    RUN_TEST(test_a_uds_software_can_rewrite_gives_no_point);
    return UNITY_END();
}
