/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tfwsim-manifest's image-slot key (tools/tfwsim/image_key.c) on the element
 * model (#163): after tfwsim_image_key_provision, a stored-mode Verify naming
 * TFW_ATECC_SLOT_IMAGE is real ECDSA under the key derived from the published
 * seed, and under no other key. The model's stored-mode flag is set to "fail",
 * so a pass can only come from the key the provisioning installed.
 */
#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "atecc.h"
#include "atecc608a_model.h"
#include "hal_mock.h"
#include "image_key.h"
#include "tfw/types.h"

/* The seed tools/tfwsim/image_key.c documents (kImageKeySeed). */
#define SEED "tfwsim-atecc608a TEST image key v1"

static const uint8_t kDigest[32] = {
    0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef, 0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe,
    0x0f, 0x1e, 0x2d, 0x3c, 0x4b, 0x5a, 0x69, 0x78, 0x87, 0x96, 0xa5, 0xb4, 0xc3, 0xd2, 0xe1, 0xf0,
};

void setUp(void)
{
    tfw_mock_reset();
    tfw_model_reset();
    tfw_model_set_verify_result(0u);
}

void tearDown(void) { }

/* A stored-mode Verify of sig over kDigest in the image slot. */
static tfw_status_t verify_stored(const uint8_t sig[64])
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_atecc_wake());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_atecc_exec(TFW_ATECC_OP_NONCE, TFW_ATECC_NONCE_PASSTHRU, 0u,
                                             kDigest, sizeof kDigest, 0, 0u, 7u));
    return tfw_atecc_exec(TFW_ATECC_OP_VERIFY, 0x00u, TFW_ATECC_SLOT_IMAGE,
                          sig, 64u, 0, 0u, 60u);
}

static void sign_with(const char *label, uint8_t sig[64])
{
    uint8_t priv[32], pub[64];

    tfw_model_p256_key(label, priv, pub);
    TEST_ASSERT_EQUAL_INT(1, tfw_model_p256_sign(priv, kDigest, sig));
}

static void test_without_the_key_the_image_slot_refuses(void)
{
    uint8_t sig[64];

    sign_with(SEED, sig);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, verify_stored(sig));
}

static void test_the_seeds_key_verifies_in_the_image_slot(void)
{
    uint8_t sig[64];

    tfwsim_image_key_provision();
    sign_with(SEED, sig);
    TEST_ASSERT_EQUAL(TFW_OK, verify_stored(sig));
}

static void test_another_key_does_not_verify_in_the_image_slot(void)
{
    uint8_t sig[64];

    tfwsim_image_key_provision();
    sign_with("tfwsim-atecc608a TEST image key v2", sig);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, verify_stored(sig));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_without_the_key_the_image_slot_refuses);
    RUN_TEST(test_the_seeds_key_verifies_in_the_image_slot);
    RUN_TEST(test_another_key_does_not_verify_in_the_image_slot);
    return UNITY_END();
}
