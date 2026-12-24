/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 application's enclave tier (src/crypto/mcxn94x/provider_els.c,
 * row #426 slice 5a) over the ELS driver and the ELS register model
 * (test/model/cortex-m/mcxn94x/els_model.h) with real P-256
 * (els_model_p256.h). tfw-boot's handoff is this suite's own: the tier byte
 * and the CDI bytes it would carry.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "uECC.h"
#include "els_model_p256.h"
#include "tfw/crypto.h"
#include "tfw/protocol.h"
#include "../../src/crypto/deviceid_p256.h"
#include "../../src/core/handoff.h"
#include "../../boot/hal/cortex-m/mcxn94x/boot_els.h"

/* The CDI tfw-boot left in its slot: not the device key's seed. */
static const uint8_t CDI_SEED[32] = {
    0xc0, 0xd1, 0x5e, 0xed, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
    13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28
};
static const uint8_t DIGEST[32] = {
    0xde, 0xad, 0xbe, 0xef, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27
};

/* tfw-boot's handoff, as src/core/handoff.c would answer it. */
static int     handoff_present;
static uint8_t handoff_tier;
static uint8_t handoff_cdi_taken;

const uint8_t *tfw_boot_handoff_tier(void)
{
    return handoff_present ? &handoff_tier : NULL;
}

uint8_t tfw_boot_handoff_take_cdi(uint8_t out[TFW_BOOT_MEASURE_LEN])
{
    if (!handoff_present || handoff_cdi_taken) {
        return 0u;
    }
    handoff_cdi_taken = 1u;
    memset(out, 0, TFW_BOOT_MEASURE_LEN);   /* boot_els.c hands over zeroes */
    return 1u;
}

static void hand_over(uint8_t tier)
{
    handoff_present = 1;
    handoff_tier = tier;
    handoff_cdi_taken = 0u;
}

static const cmd_t *last(uint32_t cmd)
{
    size_t i = ncmd;

    while (i > 0u) {
        i--;
        if (cmd_of(&cmds[i]) == cmd) {
            return &cmds[i];
        }
    }
    return NULL;
}

/* The DeviceID public key this tier must make from CDI_SEED. */
static void want_deviceid(uint8_t want[64])
{
    uint8_t data[32], seed[32];

    tfw_sha256((const uint8_t *)TFW_DEVICEID_LABEL, TFW_DEVICEID_LABEL_LEN, data);
    tfw_hmac_sha256(CDI_SEED, 32u, data, 32u, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, want));
}

static uint32_t init_ok(void)
{
    const cmd_t *kg;

    hand_over((uint8_t)TFW_CRYPTO_SOC_ENCLAVE);
    ncmd = nlog = 0;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    kg = last(TFW_ELS_CMD_KEYGEN);
    TEST_ASSERT_NOT_NULL(kg);
    return kg->kidx0;
}

static void assert_unprovisioned(void)
{
    uint8_t buf[64], sig[64], alg = 0xAAu;

    TEST_ASSERT_EQUAL_UINT16(0u, tfw_crypto_algorithms());
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_crypto_pubkey(buf));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_crypto_sign(DIGEST, sig, &alg));
    TEST_ASSERT_EQUAL_HEX8(0xAAu, alg);
}

void setUp(void)
{
    els_model_p256_reset(&P256_HOOKS);
    *ks(TFW_BOOT_ELS_CDI_SLOT) = TFW_BOOT_ELS_CDI_PROPS;
    memcpy(slot_seed[TFW_BOOT_ELS_CDI_SLOT], CDI_SEED, 32u);
    handoff_present = 0;
}

void tearDown(void)
{
    els_hooks = NULL;
    els_resolve = NULL;
}

static void test_the_tier_is_the_soc_enclave(void)
{
    TEST_ASSERT_EQUAL_INT(5, TFW_CRYPTO_SOC_ENCLAVE);
    TEST_ASSERT_EQUAL_INT(TFW_CRYPTO_SOC_ENCLAVE, tfw_crypto_tier());
}

static void test_the_deviceid_derives_from_the_cdi_slot_not_the_device_key(void)
{
    const cmd_t *kdf, *kg;
    uint8_t want[64], pub[64];
    uint32_t slot;

    slot = init_ok();
    kdf = last(TFW_ELS_CMD_HKDF);
    kg = last(TFW_ELS_CMD_KEYGEN);
    TEST_ASSERT_NOT_NULL(kdf);
    TEST_ASSERT_TRUE(kdf < kg);
    TEST_ASSERT_EQUAL_UINT32(TFW_BOOT_ELS_CDI_SLOT, kdf->kidx0);
    TEST_ASSERT_EQUAL_UINT32(slot, kdf->kidx1);
    TEST_ASSERT_TRUE(slot != TFW_BOOT_ELS_CDI_SLOT);
    TEST_ASSERT_TRUE(slot != TFW_BOOT_ELS_DUK_SLOT);
    TEST_ASSERT_NULL(last(TFW_ELS_CMD_CKDF));
    TEST_ASSERT_EQUAL_HEX32(TFW_ELS_KP_UECSG, *ks(slot) & TFW_ELS_KP_UECSG);
    TEST_ASSERT_TRUE(handoff_cdi_taken);

    want_deviceid(want);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, pub, 64);
    TEST_ASSERT_EQUAL_UINT16(TFW_ALGBIT_ECDSA_P256_SHA256, tfw_crypto_algorithms());
}

static void test_sign_is_es256_and_verifies_under_the_exported_key(void)
{
    uint8_t pub[64], sig[64], alg = 0u;
    const cmd_t *c;
    uint32_t slot;

    slot = init_ok();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(DIGEST, sig, &alg));
    TEST_ASSERT_EQUAL_HEX8(TFW_ALG_ECDSA_P256_SHA256, alg);
    c = last(TFW_ELS_CMD_ECSIGN);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_UINT32(slot, c->kidx0);
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, DIGEST, 32u, sig, uECC_secp256r1()));
}

static void test_another_tier_handoff_derives_nothing(void)
{
    static const uint8_t tiers[] = {
        (uint8_t)TFW_CRYPTO_SOFTWARE, (uint8_t)TFW_CRYPTO_SECURE_ELEMENT
    };
    size_t i;

    for (i = 0; i < sizeof tiers; i++) {
        hand_over(tiers[i]);
        ncmd = nlog = 0;
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
        TEST_ASSERT_EQUAL(0, (int)ncmd);
        TEST_ASSERT_TRUE(handoff_cdi_taken);   /* drained all the same */
        assert_unprovisioned();
    }
}

static void test_no_handoff_derives_nothing(void)
{
    ncmd = nlog = 0;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    TEST_ASSERT_EQUAL(0, (int)ncmd);
    assert_unprovisioned();
}

static void refuse_init(uint32_t cmd)
{
    hand_over((uint8_t)TFW_CRYPTO_SOC_ENCLAVE);
    ncmd = nlog = 0;
    err_cmd = cmd;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    TEST_ASSERT_NOT_NULL(last(TFW_ELS_CMD_KDELETE));
    assert_unprovisioned();
}

static void test_an_hkdf_error_deletes_the_slot(void)
{
    refuse_init(TFW_ELS_CMD_HKDF);
}

static void test_a_keygen_error_deletes_the_slot(void)
{
    refuse_init(TFW_ELS_CMD_KEYGEN);
}

static void test_a_sign_error_deletes_the_slot_and_refuses_after(void)
{
    uint8_t sig[64], alg = 0xAAu;
    uint32_t slot;

    slot = init_ok();
    ncmd = nlog = 0;
    err_cmd = TFW_ELS_CMD_ECSIGN;
    memset(sig, 0xEE, sizeof sig);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_sign(DIGEST, sig, &alg));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, sig, 64);
    TEST_ASSERT_EQUAL_HEX32(0u, *ks(slot));
    err_cmd = 0;
    assert_unprovisioned();
}

static void test_what_the_tier_does_not_have_is_unsupported(void)
{
    uint8_t buf[64];
    uint32_t n;

    (void)init_ok();
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_hmac(0u, DIGEST, 32u, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_random(buf, 8u));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_counter(0u, &n));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_verify_operator(DIGEST, buf, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_verify_image(DIGEST, buf));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_tier_is_the_soc_enclave);
    RUN_TEST(test_the_deviceid_derives_from_the_cdi_slot_not_the_device_key);
    RUN_TEST(test_sign_is_es256_and_verifies_under_the_exported_key);
    RUN_TEST(test_another_tier_handoff_derives_nothing);
    RUN_TEST(test_no_handoff_derives_nothing);
    RUN_TEST(test_an_hkdf_error_deletes_the_slot);
    RUN_TEST(test_a_keygen_error_deletes_the_slot);
    RUN_TEST(test_a_sign_error_deletes_the_slot_and_refuses_after);
    RUN_TEST(test_what_the_tier_does_not_have_is_unsupported);
    return UNITY_END();
}
