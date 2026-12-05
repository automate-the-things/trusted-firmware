/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core's PSA Crypto provider (#608 slice 3) over the host PSA fake
 * (test/mock/psa_fake.c). The slice 1 and 2 core vectors run over this
 * provider in test_dice_core_psa (mk/host.mk), from test_dice_core.c itself.
 */
#include <string.h>
#include "unity.h"
#include "psa/crypto.h"
#include "crypto/sha256.h"
#include "crypto/deviceid_p256.h"

static const uint8_t SECRET[32] = {
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
    0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10,
    0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20
};
static const uint8_t LABEL[] = { 't', 'f', 'w', '-', 'l', 'a', 'b', 'e', 'l' };

void setUp(void)
{
    psa_fake_reset();
}

void tearDown(void)
{
}

/* A P-256 signing key by HKDF-Extract over (salt, secret), with attr. */
static psa_status_t fake_derive(const psa_key_attributes_t *attr, psa_key_id_t *id)
{
    psa_key_derivation_operation_t op = PSA_KEY_DERIVATION_OPERATION_INIT;
    psa_status_t st;

    st = psa_key_derivation_setup(&op, PSA_ALG_HKDF_EXTRACT(PSA_ALG_SHA_256));
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SALT,
                                            SECRET, sizeof SECRET);
    }
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SECRET,
                                            LABEL, sizeof LABEL);
    }
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_output_key(attr, &op, id);
    }
    (void)psa_key_derivation_abort(&op);
    return st;
}

static psa_key_attributes_t signing_attributes(void)
{
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;

    psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&a, 256u);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&a, PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256));
    return a;
}

/* The fake's key is deviceid_p256.c's key over HMAC-SHA256(salt, secret),
 * the soft provider's derive, so the soft vectors hold over it. */
static void test_fake_key_is_the_soft_key_over_hmac_of_salt_and_secret(void)
{
    psa_key_attributes_t a = signing_attributes();
    psa_key_id_t id = PSA_KEY_ID_NULL;
    uint8_t seed[32], ref[64], out[65], digest[32], sig[64], refsig[64];
    size_t  n = 0u;

    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, fake_derive(&a, &id));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_open_derivations());
    tfw_hmac_sha256(SECRET, 32u, LABEL, (uint16_t)sizeof LABEL, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, ref));
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, psa_export_public_key(id, out, sizeof out, &n));
    TEST_ASSERT_EQUAL_size_t(65u, n);
    TEST_ASSERT_EQUAL_HEX8(0x04u, out[0]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, &out[1], 64);

    tfw_sha256(LABEL, (uint16_t)sizeof LABEL, digest);
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS,
        psa_sign_hash(id, PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256), digest, 32u,
                      sig, sizeof sig, &n));
    TEST_ASSERT_TRUE(tfw_deviceid_p256_sign(seed, digest, refsig));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(refsig, sig, 64);
}

/* The fake refuses a key that could leave the partition or serve a second
 * algorithm, and a sign under an algorithm that is not the key's. */
static void test_fake_refuses_export_usage_and_a_second_algorithm(void)
{
    psa_key_attributes_t a = signing_attributes();
    psa_key_id_t id = PSA_KEY_ID_NULL;
    uint8_t digest[32] = { 0 }, sig[64];
    size_t  n = 0u;

    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_EXPORT);
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED, fake_derive(&a, &id));
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_COPY);
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED, fake_derive(&a, &id));
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_enrollment_algorithm(&a, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED, fake_derive(&a, &id));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL_UINT(3u, psa_fake_made());

    a = signing_attributes();
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, fake_derive(&a, &id));
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED,
        psa_sign_hash(id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), digest, 32u,
                      sig, sizeof sig, &n));
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, psa_destroy_key(id));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fake_key_is_the_soft_key_over_hmac_of_salt_and_secret);
    RUN_TEST(test_fake_refuses_export_usage_and_a_second_algorithm);
    return UNITY_END();
}
