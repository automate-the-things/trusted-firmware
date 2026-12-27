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
#include "tz/dice_crypto.h"

static const uint8_t SECRET[32] = {
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
    0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10,
    0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20
};
static const uint8_t LABEL[] = { 't', 'f', 'w', '-', 'l', 'a', 'b', 'e', 'l' };

static const uint8_t SECRET2[32] = {
    0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
    0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf,
    0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7,
    0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xdd, 0xde, 0xdf
};
static const uint8_t LABEL2[] = { 'a', 'l', 'i', 'a', 's' };

/* Defined in src/tz/tfm/dice_crypto_psa.c. */
extern const tfw_dice_crypto_t tfw_dice_crypto_psa;
#define P (&tfw_dice_crypto_psa)

/* Every PSA error code the header names. */
static const psa_status_t ERRORS[] = {
    PSA_ERROR_GENERIC_ERROR, PSA_ERROR_NOT_PERMITTED, PSA_ERROR_NOT_SUPPORTED,
    PSA_ERROR_INVALID_ARGUMENT, PSA_ERROR_INVALID_HANDLE, PSA_ERROR_BAD_STATE,
    PSA_ERROR_BUFFER_TOO_SMALL, PSA_ERROR_ALREADY_EXISTS, PSA_ERROR_DOES_NOT_EXIST,
    PSA_ERROR_INSUFFICIENT_MEMORY, PSA_ERROR_INSUFFICIENT_STORAGE,
    PSA_ERROR_INSUFFICIENT_DATA, PSA_ERROR_COMMUNICATION_FAILURE,
    PSA_ERROR_STORAGE_FAILURE, PSA_ERROR_HARDWARE_FAILURE,
    PSA_ERROR_INSUFFICIENT_ENTROPY, PSA_ERROR_INVALID_SIGNATURE,
    PSA_ERROR_CORRUPTION_DETECTED, PSA_ERROR_DATA_CORRUPT, PSA_ERROR_DATA_INVALID
};

void setUp(void)
{
    P->clear();
    psa_fake_reset();
}

void tearDown(void)
{
}

/* The soft provider's P-256 scalar for (SECRET, LABEL), imported with attr;
 * seed gets HMAC-SHA256(SECRET, LABEL). */
static psa_status_t fake_import(const psa_key_attributes_t *attr, psa_key_id_t *id,
                                uint8_t seed[32])
{
    uint8_t d[32];

    tfw_hmac_sha256(SECRET, 32u, LABEL, (uint16_t)sizeof LABEL, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_scalar(seed, d));
    return psa_import_key(attr, d, sizeof d, id);
}

/* PSA draws no key from a SECRET given as bytes: the sequence the provider
 * once used (HKDF-Extract, salt and secret by input_bytes, output_key) is
 * refused, and no key is made. */
static void test_fake_refuses_output_key_after_an_input_bytes_secret(void)
{
    psa_key_derivation_operation_t op = PSA_KEY_DERIVATION_OPERATION_INIT;
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id = PSA_KEY_ID_NULL;

    psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&a, 256u);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&a, PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256));
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS,
        psa_key_derivation_setup(&op, PSA_ALG_HKDF_EXTRACT(PSA_ALG_SHA_256)));
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS,
        psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SALT,
                                       SECRET, sizeof SECRET));
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS,
        psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SECRET,
                                       LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED,
                            psa_key_derivation_output_key(&a, &op, &id));
    TEST_ASSERT_EQUAL_UINT32(PSA_KEY_ID_NULL, id);
    TEST_ASSERT_EQUAL(PSA_SUCCESS, psa_key_derivation_abort(&op));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_open_derivations());
}

/* The fake refuses a P-256 private value outside [1, n-1]. */
static void test_fake_import_refuses_a_value_that_is_no_scalar(void)
{
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id = PSA_KEY_ID_NULL;
    uint8_t d[32];

    psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&a, 256u);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&a, PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256));
    memset(d, 0, sizeof d);
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_INVALID_ARGUMENT,
                            psa_import_key(&a, d, sizeof d, &id));
    memset(d, 0xff, sizeof d);
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_INVALID_ARGUMENT,
                            psa_import_key(&a, d, sizeof d, &id));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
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

    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, fake_import(&a, &id, seed));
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
    uint8_t digest[32] = { 0 }, sig[64], seed[32];
    size_t  n = 0u;

    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_EXPORT);
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED, fake_import(&a, &id, seed));
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_COPY);
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED, fake_import(&a, &id, seed));
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_enrollment_algorithm(&a, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED, fake_import(&a, &id, seed));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL_UINT(3u, psa_fake_made());

    a = signing_attributes();
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, fake_import(&a, &id, seed));
    TEST_ASSERT_EQUAL_INT32(PSA_ERROR_NOT_PERMITTED,
        psa_sign_hash(id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), digest, 32u,
                      sig, sizeof sig, &n));
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, psa_destroy_key(id));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
}

static void assert_dice_key_attributes(const psa_key_attributes_t *a)
{
    TEST_ASSERT_NOT_NULL(a);
    TEST_ASSERT_EQUAL_HEX16(PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1), a->type);
    TEST_ASSERT_EQUAL_size_t(256u, a->bits);
    TEST_ASSERT_EQUAL_HEX32(PSA_KEY_LIFETIME_VOLATILE, a->lifetime);
    /* SIGN_HASH alone: no EXPORT, no COPY, no message or verify usage. */
    TEST_ASSERT_EQUAL_HEX32(PSA_KEY_USAGE_SIGN_HASH, a->usage);
    /* One algorithm: deterministic ECDSA over SHA-256, no second one. */
    TEST_ASSERT_EQUAL_HEX32(PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256), a->alg);
    TEST_ASSERT_EQUAL_HEX32(PSA_ALG_NONE, a->alg2);
}

/* The one-use key derive makes the seed with: HMAC-SHA256 only. */
static void assert_seed_key_attributes(const psa_key_attributes_t *a)
{
    TEST_ASSERT_NOT_NULL(a);
    TEST_ASSERT_EQUAL_HEX16(PSA_KEY_TYPE_HMAC, a->type);
    TEST_ASSERT_EQUAL_size_t(256u, a->bits);
    TEST_ASSERT_EQUAL_HEX32(PSA_KEY_USAGE_SIGN_MESSAGE, a->usage);
    TEST_ASSERT_EQUAL_HEX32(PSA_ALG_HMAC(PSA_ALG_SHA_256), a->alg);
    TEST_ASSERT_EQUAL_HEX32(PSA_ALG_NONE, a->alg2);
}

static void derive_both(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_DEVICEID, SECRET, LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_ALIAS, SECRET2, LABEL2, sizeof LABEL2));
}

/* Each key is a derived P-256 signing key with the one policy the plan
 * names, and it is the soft provider's key for the same secret and label. */
static void test_provider_keys_sign_hash_only_one_algorithm_not_exportable(void)
{
    psa_key_attributes_t live;
    uint8_t seed[32], ref[64], pub[64], digest[32], sig[64], refsig[64];
    unsigned i;

    derive_both();
    /* Per key: the seed's HMAC key, then the signing key; no derivation. */
    TEST_ASSERT_EQUAL_UINT(4u, psa_fake_made());
    TEST_ASSERT_EQUAL_UINT(2u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_calls(PSA_FAKE_KDF_SETUP));
    TEST_ASSERT_EQUAL_UINT(2u, psa_fake_calls(PSA_FAKE_MAC_COMPUTE));
    for (i = 0u; i < 4u; i += 2u) {
        assert_seed_key_attributes(psa_fake_made_attributes(i));
        TEST_ASSERT_FALSE(psa_fake_key_alive(psa_fake_made_id(i)));
        assert_dice_key_attributes(psa_fake_made_attributes(i + 1u));
        TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS,
                                psa_get_key_attributes(psa_fake_made_id(i + 1u), &live));
        assert_dice_key_attributes(&live);
    }

    tfw_hmac_sha256(SECRET2, 32u, LABEL2, (uint16_t)sizeof LABEL2, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, ref));
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_ALIAS, pub));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ref, pub, 64);
    TEST_ASSERT_EQUAL(TFW_OK, P->sha256(LABEL, (uint16_t)sizeof LABEL, digest));
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_sign(TFW_DICE_KEY_ALIAS, digest, sig));
    TEST_ASSERT_TRUE(tfw_deviceid_p256_sign(seed, digest, refsig));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(refsig, sig, 64);
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_calls(PSA_FAKE_SIGN_HASH));
}

/* A second derive replaces the slot's key and destroys the first. */
static void test_derive_replaces_and_destroys_the_slots_key(void)
{
    psa_key_id_t first;

    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_DEVICEID, SECRET, LABEL, sizeof LABEL));
    first = psa_fake_made_id(1u);
    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_DEVICEID, SECRET2, LABEL, sizeof LABEL));
    TEST_ASSERT_FALSE(psa_fake_key_alive(first));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_live_keys());
}

/* An empty slot or a bad argument is refused before any PSA call. */
static void test_empty_slot_and_bad_arguments_are_refused(void)
{
    uint8_t out[64], digest[32] = { 0 };

    memset(out, 0xa5, sizeof out);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_DEVICEID, out));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_sign(TFW_DICE_KEY_ALIAS, digest, out));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_COUNT, out));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, P->derive(TFW_DICE_KEY_COUNT, SECRET, LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, P->derive(TFW_DICE_KEY_ALIAS, NULL, LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, P->derive(TFW_DICE_KEY_ALIAS, SECRET, NULL, 0u));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xa5u, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_calls(PSA_FAKE_EXPORT_PUBLIC));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_calls(PSA_FAKE_SIGN_HASH));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_calls(PSA_FAKE_IMPORT));
}

/* One failing PSA call inside derive: the slot is left empty, the
 * derivation aborted, the other slot's key untouched. */
static void derive_fails(psa_fake_call_t call, unsigned nth, psa_status_t err)
{
    uint8_t pub[64];

    setUp();
    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_DEVICEID, SECRET, LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_ALIAS, SECRET2, LABEL2, sizeof LABEL2));
    psa_fake_fail(call, nth, err);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      P->derive(TFW_DICE_KEY_ALIAS, SECRET, LABEL2, sizeof LABEL2));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_open_derivations());
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_ALIAS, pub));
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_DEVICEID, pub));
}

/* Each PSA error, from each PSA call the provider makes, is TFW_ERR_CRYPTO,
 * and nothing is written to the output. */
static void test_each_psa_error_is_crypto_and_writes_nothing(void)
{
    uint8_t out[64], digest[32] = { 0 };
    size_t  e;

    for (e = 0u; e < sizeof ERRORS / sizeof ERRORS[0]; e++) {
        derive_fails(PSA_FAKE_IMPORT, 1u, ERRORS[e]);
        derive_fails(PSA_FAKE_MAC_COMPUTE, 1u, ERRORS[e]);
        derive_fails(PSA_FAKE_IMPORT, 2u, ERRORS[e]);

        setUp();
        derive_both();
        memset(out, 0xa5, sizeof out);
        psa_fake_fail(PSA_FAKE_HASH_COMPUTE, 1u, ERRORS[e]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->sha256(LABEL, (uint16_t)sizeof LABEL, out));
        psa_fake_fail(PSA_FAKE_EXPORT_PUBLIC, 1u, ERRORS[e]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_DEVICEID, out));
        psa_fake_fail(PSA_FAKE_SIGN_HASH, 1u, ERRORS[e]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_sign(TFW_DICE_KEY_ALIAS, digest, out));
        TEST_ASSERT_EACH_EQUAL_HEX8(0xa5u, out, sizeof out);
    }
}

/* clear destroys both keys; the slots are empty after it, and a second
 * clear asks PSA for nothing. */
static void test_clear_destroys_both_keys(void)
{
    psa_key_id_t dev, alias;
    uint8_t      pub[64];
    unsigned     before;

    derive_both();
    dev = psa_fake_made_id(1u);
    alias = psa_fake_made_id(3u);
    before = psa_fake_calls(PSA_FAKE_DESTROY);
    P->clear();
    TEST_ASSERT_FALSE(psa_fake_key_alive(dev));
    TEST_ASSERT_FALSE(psa_fake_key_alive(alias));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL_UINT(before + 2u, psa_fake_calls(PSA_FAKE_DESTROY));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_DEVICEID, pub));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_ALIAS, pub));
    P->clear();
    TEST_ASSERT_EQUAL_UINT(before + 2u, psa_fake_calls(PSA_FAKE_DESTROY));
}

/* A key whose destroy fails stays held, unusable, and clear destroys it
 * on the next try; the other key's destroy is not held up by it. */
static void test_clear_keeps_a_key_it_could_not_destroy_and_retries(void)
{
    psa_key_id_t dev, alias;
    uint8_t      pub[64];
    size_t       e;

    for (e = 0u; e < sizeof ERRORS / sizeof ERRORS[0]; e++) {
        setUp();
        derive_both();
        dev = psa_fake_made_id(1u);
        alias = psa_fake_made_id(3u);
        psa_fake_fail(PSA_FAKE_DESTROY, 1u, ERRORS[e]);
        P->clear();
        TEST_ASSERT_TRUE(psa_fake_key_alive(dev));
        TEST_ASSERT_FALSE(psa_fake_key_alive(alias));
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_DEVICEID, pub));
        TEST_ASSERT_EQUAL_UINT(0u, psa_fake_calls(PSA_FAKE_EXPORT_PUBLIC));
        P->clear();
        TEST_ASSERT_FALSE(psa_fake_key_alive(dev));
        TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());
    }
}

/* derive never drops a key PSA would not destroy: it answers
 * TFW_ERR_CRYPTO and makes nothing, and the next derive retries the
 * destroy before it replaces the key. */
static void test_derive_refuses_to_replace_a_key_it_could_not_destroy(void)
{
    psa_key_id_t first;
    uint8_t      pub[64];
    unsigned     imports;

    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_DEVICEID, SECRET, LABEL, sizeof LABEL));
    first = psa_fake_made_id(1u);
    imports = psa_fake_calls(PSA_FAKE_IMPORT);
    psa_fake_fail(PSA_FAKE_DESTROY, 1u, PSA_ERROR_HARDWARE_FAILURE);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      P->derive(TFW_DICE_KEY_DEVICEID, SECRET2, LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL_UINT(imports, psa_fake_calls(PSA_FAKE_IMPORT));
    TEST_ASSERT_TRUE(psa_fake_key_alive(first));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_DEVICEID, pub));

    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_DEVICEID, SECRET2, LABEL, sizeof LABEL));
    TEST_ASSERT_FALSE(psa_fake_key_alive(first));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_live_keys());
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_DEVICEID, pub));
}

/* The seed's HMAC key holds the secret: a failed destroy of it fails the
 * derive, and the handle is kept so the next derive or clear destroys it. */
static void test_a_seed_key_it_could_not_destroy_is_kept_and_retried(void)
{
    psa_key_id_t mac;

    psa_fake_fail(PSA_FAKE_DESTROY, 1u, PSA_ERROR_GENERIC_ERROR);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      P->derive(TFW_DICE_KEY_DEVICEID, SECRET, LABEL, sizeof LABEL));
    mac = psa_fake_made_id(0u);
    TEST_ASSERT_TRUE(psa_fake_key_alive(mac));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_live_keys());
    P->clear();
    TEST_ASSERT_FALSE(psa_fake_key_alive(mac));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_live_keys());

    psa_fake_fail(PSA_FAKE_DESTROY, 1u, PSA_ERROR_GENERIC_ERROR);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      P->derive(TFW_DICE_KEY_DEVICEID, SECRET, LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL(TFW_OK, P->derive(TFW_DICE_KEY_DEVICEID, SECRET, LABEL, sizeof LABEL));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_live_keys());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fake_refuses_output_key_after_an_input_bytes_secret);
    RUN_TEST(test_fake_import_refuses_a_value_that_is_no_scalar);
    RUN_TEST(test_fake_key_is_the_soft_key_over_hmac_of_salt_and_secret);
    RUN_TEST(test_fake_refuses_export_usage_and_a_second_algorithm);
    RUN_TEST(test_provider_keys_sign_hash_only_one_algorithm_not_exportable);
    RUN_TEST(test_derive_replaces_and_destroys_the_slots_key);
    RUN_TEST(test_empty_slot_and_bad_arguments_are_refused);
    RUN_TEST(test_each_psa_error_is_crypto_and_writes_nothing);
    RUN_TEST(test_clear_destroys_both_keys);
    RUN_TEST(test_clear_keeps_a_key_it_could_not_destroy_and_retries);
    RUN_TEST(test_derive_refuses_to_replace_a_key_it_could_not_destroy);
    RUN_TEST(test_a_seed_key_it_could_not_destroy_is_kept_and_retried);
    return UNITY_END();
}
