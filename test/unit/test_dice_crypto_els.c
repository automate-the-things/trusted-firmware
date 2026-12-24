/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 EdgeLock DICE provider (src/crypto/mcxn94x/dice_crypto_els.c,
 * row #426 slice 4) over the ELS driver and the ELS register model
 * (test/model/cortex-m/mcxn94x/els_model.h) with real P-256
 * (els_model_p256.h). The suite never names a slot: it reads the provider's
 * slots from the commands the provider issued.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "uECC.h"
#include "els_model_p256.h"
#include "../../src/crypto/mcxn94x/dice_crypto_els.h"

static const uint8_t SECRET[32] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
    17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32
};
static const uint8_t LABEL[] = { 'D', 'I', 'C', 'E', '-', 'e', 'l', 's' };
static const uint8_t DIGEST[32] = {
    0xde, 0xad, 0xbe, 0xef, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27
};

static const tfw_dice_crypto_t *const P = &tfw_dice_crypto_els;

/* The last command of kind cmd, or NULL. */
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

/* Derives key and returns the slot the provider made it in. */
static uint32_t derive_ok(tfw_dice_key_t key)
{
    const cmd_t *kg;

    ncmd = nlog = 0;
    TEST_ASSERT_EQUAL(TFW_OK, P->derive(key, SECRET, LABEL, (uint8_t)sizeof LABEL));
    kg = last(TFW_ELS_CMD_KEYGEN);
    TEST_ASSERT_NOT_NULL(kg);
    return kg->kidx0;
}

static void assert_deleted(uint32_t slot)
{
    static const uint8_t zero[32];

    TEST_ASSERT_EQUAL_HEX32(0u, *ks(slot));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, slot_seed[slot], 32);
}

static void assert_no_keys(void)
{
    uint8_t buf[64], sig[64];

    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_DEVICEID, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_ALIAS, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_sign(TFW_DICE_KEY_DEVICEID, DIGEST, sig));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_sign(TFW_DICE_KEY_ALIAS, DIGEST, sig));
}

void setUp(void)
{
    els_model_p256_reset(&P256_HOOKS);
}

void tearDown(void)
{
    P->clear();
    els_hooks = NULL;
    els_resolve = NULL;
}

static void test_sha256_is_sha256(void)
{
    uint8_t want[32], got[32];

    tfw_sha256(LABEL, sizeof LABEL, want);
    TEST_ASSERT_EQUAL(TFW_OK, P->sha256(LABEL, sizeof LABEL, got));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, 32);
}

/* HKDF from the device key slot with SHA-256(secret || label), then KEYGEN
 * in the derived slot; the public key is KEYGEN's. */
static void test_derive_is_hkdf_of_secret_and_label_then_keygen(void)
{
    const cmd_t *kdf, *kg;
    uint8_t data[32], seed[32], want[64], pub[64];
    tfw_sha256_t h;
    uint32_t slot, duk;

    slot = derive_ok(TFW_DICE_KEY_DEVICEID);
    kdf = last(TFW_ELS_CMD_HKDF);
    kg = last(TFW_ELS_CMD_KEYGEN);
    TEST_ASSERT_NOT_NULL(kdf);
    TEST_ASSERT_TRUE(kdf < kg);
    duk = kdf->kidx0;
    TEST_ASSERT_EQUAL_UINT32(slot, kdf->kidx1);
    TEST_ASSERT_TRUE(duk != slot);
    TEST_ASSERT_EQUAL_HEX32(ELS_DUK_PROPS, *ks(duk));
    TEST_ASSERT_EQUAL_HEX32(TFW_ELS_KP_UKGSRC, kdf->kpropin & TFW_ELS_KP_UKGSRC);
    TEST_ASSERT_EQUAL_HEX32(TFW_ELS_KP_UECSG, *ks(slot) & TFW_ELS_KP_UECSG);
    TEST_ASSERT_NULL(last(TFW_ELS_CMD_CKDF));

    tfw_sha256_init(&h);
    tfw_sha256_update(&h, SECRET, 32u);
    tfw_sha256_update(&h, LABEL, sizeof LABEL);
    tfw_sha256_final(&h, data);
    tfw_hmac_sha256(DUK_SEED, 32u, data, 32u, seed);
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, want));
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_DEVICEID, pub));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, pub, 64);
}

static void test_the_two_keys_take_two_slots(void)
{
    uint8_t dev[64], alias[64];
    uint32_t s0, s1;

    s0 = derive_ok(TFW_DICE_KEY_DEVICEID);
    s1 = derive_ok(TFW_DICE_KEY_ALIAS);
    TEST_ASSERT_TRUE(s0 != s1);
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_DEVICEID, dev));
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_ALIAS, alias));
    /* Same secret and label, same device key: the same key pair. */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(dev, alias, 64);
}

static void test_sign_verifies_under_the_public_key(void)
{
    uint8_t pub[64], sig[64];
    const cmd_t *c;
    uint32_t slot;

    slot = derive_ok(TFW_DICE_KEY_ALIAS);
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_ALIAS, pub));
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_sign(TFW_DICE_KEY_ALIAS, DIGEST, sig));
    c = last(TFW_ELS_CMD_ECSIGN);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_UINT32(slot, c->kidx0);
    TEST_ASSERT_EQUAL_UINT32(32u, c->src0_len);
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, DIGEST, 32u, sig, uECC_secp256r1()));
}

static void test_clear_deletes_both_slots_and_refuses_after(void)
{
    uint32_t s0, s1;

    s0 = derive_ok(TFW_DICE_KEY_DEVICEID);
    s1 = derive_ok(TFW_DICE_KEY_ALIAS);
    P->clear();
    assert_deleted(s0);
    assert_deleted(s1);
    assert_no_keys();
}

static void test_before_derive_is_refused(void)
{
    assert_no_keys();
}

/* A refusal of the alias derive, with the DeviceID key already held. */
static void refuse_derive(uint32_t cmd, int hang)
{
    uint8_t buf[64];
    uint32_t s0;

    s0 = derive_ok(TFW_DICE_KEY_DEVICEID);
    TEST_ASSERT_EQUAL(TFW_OK, P->p256_public(TFW_DICE_KEY_DEVICEID, buf));
    ncmd = nlog = 0;
    if (hang) {
        hang_cmd = cmd;
    } else {
        err_cmd = cmd;
    }
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->derive(TFW_DICE_KEY_ALIAS, SECRET, LABEL,
                                                (uint8_t)sizeof LABEL));
    TEST_ASSERT_EQUAL_UINT32(0u, err_cmd | hang_cmd);
    TEST_ASSERT_NOT_NULL(last(TFW_ELS_CMD_HKDF));
    assert_deleted(s0);
    assert_deleted(last(TFW_ELS_CMD_HKDF)->kidx1);
    assert_no_keys();
}

static void test_hkdf_error_refuses_and_deletes_both(void)   { refuse_derive(TFW_ELS_CMD_HKDF, 0); }
static void test_hkdf_timeout_refuses_and_deletes_both(void) { refuse_derive(TFW_ELS_CMD_HKDF, 1); }
static void test_keygen_error_refuses_and_deletes_both(void) { refuse_derive(TFW_ELS_CMD_KEYGEN, 0); }
static void test_keygen_timeout_refuses_and_deletes_both(void) { refuse_derive(TFW_ELS_CMD_KEYGEN, 1); }

static void refuse_sign(int hang)
{
    uint8_t sig[64];
    uint32_t s0, s1;

    s0 = derive_ok(TFW_DICE_KEY_DEVICEID);
    s1 = derive_ok(TFW_DICE_KEY_ALIAS);
    ncmd = nlog = 0;
    if (hang) {
        hang_cmd = TFW_ELS_CMD_ECSIGN;
    } else {
        err_cmd = TFW_ELS_CMD_ECSIGN;
    }
    memset(sig, 0xEE, sizeof sig);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_sign(TFW_DICE_KEY_ALIAS, DIGEST, sig));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, sig, 64);
    assert_deleted(s0);
    assert_deleted(s1);
    assert_no_keys();
}

static void test_sign_error_refuses_and_deletes_both(void)   { refuse_sign(0); }
static void test_sign_timeout_refuses_and_deletes_both(void) { refuse_sign(1); }

static void test_bad_arguments(void)
{
    uint8_t buf[64];

    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, P->derive(TFW_DICE_KEY_COUNT, SECRET, LABEL, 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, P->derive(TFW_DICE_KEY_ALIAS, NULL, LABEL, 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, P->derive(TFW_DICE_KEY_ALIAS, SECRET, NULL, 1u));
    TEST_ASSERT_EQUAL_size_t(0u, ncmd);
    (void)derive_ok(TFW_DICE_KEY_ALIAS);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_public(TFW_DICE_KEY_COUNT, buf));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, P->p256_sign(TFW_DICE_KEY_COUNT, DIGEST, buf));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sha256_is_sha256);
    RUN_TEST(test_derive_is_hkdf_of_secret_and_label_then_keygen);
    RUN_TEST(test_the_two_keys_take_two_slots);
    RUN_TEST(test_sign_verifies_under_the_public_key);
    RUN_TEST(test_clear_deletes_both_slots_and_refuses_after);
    RUN_TEST(test_before_derive_is_refused);
    RUN_TEST(test_hkdf_error_refuses_and_deletes_both);
    RUN_TEST(test_hkdf_timeout_refuses_and_deletes_both);
    RUN_TEST(test_keygen_error_refuses_and_deletes_both);
    RUN_TEST(test_keygen_timeout_refuses_and_deletes_both);
    RUN_TEST(test_sign_error_refuses_and_deletes_both);
    RUN_TEST(test_sign_timeout_refuses_and_deletes_both);
    RUN_TEST(test_bad_arguments);
    return UNITY_END();
}
