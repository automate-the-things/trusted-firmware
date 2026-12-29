/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The crypto provider over the i.MX 95 EdgeLock Enclave (src/crypto/ele),
 * run against the model enclave behind the register model's ELE MU.
 *
 * The board's TFW_IMX95_ELE_MU_BASE stays zero: the test reaches the
 * model's MU through tfw_ele_provider_init_on(), the seam in
 * ele_provider.h. A wrapper around the model enclave records each request
 * and can fail one chosen command, so the fail-closed paths are reached
 * without changing the model. The image key slot and the NVM window that
 * holds the platform block are this file's.
 */
#include <string.h>

#include "unity.h"

#include "imx95_ele_model.h"
#include "imx95_model.h"
#include "ele_mu.h"
#include "uECC.h"

#include "tfw/boot.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "tfw/status.h"
#include "tfw/types.h"

#include "boot_platform.h"
#include "../../src/crypto/ele/ele_provider.h"

#define MU 0x60200000u
#define LOG_MAX 64u

/* In place of p256_key_slot.c. Writable here so each test installs the key it
 * needs; the provider only reads it. */
uint8_t tfw_boot_p256_key[64];

static struct tfw_imx95_model *m;

static uint8_t  fail_cmd;            /* 0 = none: command to answer with failure */
static uint8_t  log_cmd[LOG_MAX];    /* command of each request, in order */
static uint32_t log_n;
static uint32_t gen_lifetime;        /* word 5 of the last key generate */
static uint32_t gen_count;
static uint8_t  block[TFW_BOOT_EE_BLOCK_LEN]; /* the platform block */
static tfw_status_t nvm_status;      /* what the NVM window answers */

/* Copies the block whatever it answers: a caller that ignores the status
 * reads a block that parses. */
tfw_status_t tfw_hal_nvm_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    TEST_ASSERT_EQUAL_UINT16(TFW_BOOT_EE_BASE, addr);
    TEST_ASSERT_EQUAL_UINT8(sizeof block, len);
    memcpy(buf, block, len);
    return nvm_status;
}

static uint8_t cmd_of(uint32_t hdr)
{
    return (uint8_t)((hdr >> 16) & 0xFFu);
}

static void enclave(struct tfw_imx95_model *mm)
{
    uint8_t cmd = cmd_of(mm->ele.req[0]);

    if (log_n < LOG_MAX) {
        log_cmd[log_n] = cmd;
    }
    log_n++;
    if (cmd == TFW_ELE_KEY_GENERATE) {
        gen_lifetime = mm->ele.req[5];
        gen_count++;
    }
    tfw_imx95_ele_model_answer(mm);
    if (fail_cmd != 0u && cmd == fail_cmd && mm->ele.rsp_len > 1u) {
        mm->ele.rsp[1] = TFW_ELE_STATUS_FAIL;
    }
}

static uint32_t count_cmd(uint8_t cmd)
{
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < log_n && i < LOG_MAX; i++) {
        if (log_cmd[i] == cmd) {
            n++;
        }
    }
    return n;
}

static void digest_of(const char *s, uint8_t out[TFW_SHA256_LEN])
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256((const uint8_t *)s,
                                                (uint16_t)strlen(s), out));
}

void setUp(void)
{
    struct tfw_ele_provider_dma *d = tfw_ele_provider_dma();

    /* Forget any provider state left by the last test; sends nothing. */
    (void)tfw_ele_provider_init_on(0u);

    tfw_imx95_model_reset();
    tfw_imx95_ele_model_reset();
    m = tfw_imx95_model_get();
    m->ele.mu_base = MU;
    m->ele.par     = 0x00000408u;   /* 8 transmit registers, 4 receive */
    m->ele.enclave = enclave;
    TEST_ASSERT_EQUAL_INT(0, tfw_imx95_ele_model_map(tfw_ele_provider_addr(d),
                                                     d, sizeof(*d)));
    fail_cmd = 0u;
    memset(log_cmd, 0, sizeof log_cmd);
    log_n = 0u;
    gen_lifetime = 0xFFFFFFFFu;
    gen_count = 0u;
    memset(tfw_boot_p256_key, 0xFF, sizeof tfw_boot_p256_key);
    memset(block, 0xFF, sizeof block);
    nvm_status = TFW_OK;
}

void tearDown(void)
{
}

static void up(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_ele_provider_init_on(MU));
}

/* What CAPS reads while the enclave is not up. */
static void reports_no_tier(void)
{
    TEST_ASSERT_EQUAL(TFW_CRYPTO_NONE, tfw_crypto_tier());
    TEST_ASSERT_EQUAL_HEX16(0u, tfw_crypto_algorithms());
}

/* Write a platform block whose pin is the hash of `key`. */
static void pin(const uint8_t key[64])
{
    tfw_boot_platform_t p;

    memset(&p, 0, sizeof p);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(key, 64u, p.pubkey_hash));
    tfw_boot_platform_serialise(&p, block);
}

/* A key pair that is not the enclave's, derived from `name`, and its
 * signature over `digest`. */
static void sign_as(const char *name, const uint8_t digest[32], uint8_t pub[64],
                    uint8_t sig[64])
{
    uint8_t priv[32];

    digest_of(name, priv);
    TEST_ASSERT_EQUAL_INT(1, uECC_compute_public_key(priv, pub, uECC_secp256r1()));
    TEST_ASSERT_EQUAL_INT(1, uECC_sign(priv, digest, 32u, sig, uECC_secp256r1()));
}

/* The provider up, the slot and the pin holding one image key, and that key's
 * signature over `digest`. */
static void image_signed(uint8_t digest[32], uint8_t sig[64])
{
    up();
    digest_of("image", digest);
    sign_as("image key", digest, tfw_boot_p256_key, sig);
    pin(tfw_boot_p256_key);
}

void test_init_refuses_a_zero_base_and_sends_nothing(void)
{
    uint8_t pub[64];

    /* TFW_IMX95_ELE_MU_BASE stays zero until slice 4 fills it from IMX95SRM:
     * init refuses on it. */
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_init());
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_ele_provider_init_on(0u));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->ele.requests);
    TEST_ASSERT_EQUAL_UINT32(0u, log_n);
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_imx95_ele_model_get()->answered);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_crypto_pubkey(pub));
    reports_no_tier();
}

void test_sign_verifies_under_the_provider_pubkey(void)
{
    uint8_t digest[32], sig[64], pub[64];
    uint8_t alg = 0u;

    up();
    /* Up already: init again sends nothing. */
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    TEST_ASSERT_EQUAL_UINT32(before, log_n);

    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    TEST_ASSERT_EQUAL_MEMORY(tfw_imx95_ele_model_get()->pub, pub, sizeof pub);
    digest_of("trusted firmware", digest);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_UINT8(TFW_ALG_ECDSA_P256_SHA256, alg);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_GENERATE));
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, digest, sizeof digest, sig,
                                         uECC_secp256r1()));
}

void test_changed_message_does_not_verify(void)
{
    uint8_t digest[32], other[32], sig[64], pub[64];
    uint8_t alg = 0u;

    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    digest_of("trusted firmware", digest);
    digest_of("trusted firmwarf", other);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(pub, other, sizeof other, sig,
                                         uECC_secp256r1()));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      tfw_crypto_verify_operator(other, sig, pub));
}

void test_verify_operator_accepts_good_refuses_bad(void)
{
    uint8_t digest[32], sig[64], pub[64], bad[64];
    uint8_t alg = 0u;

    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    digest_of("operator request", digest);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));

    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_operator(digest, sig, pub));
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));
    /* The key travels in the call: the enclave saw this key. */
    TEST_ASSERT_EQUAL_MEMORY(pub, tfw_ele_provider_dma()->peer, sizeof pub);

    memcpy(bad, sig, sizeof bad);
    bad[10] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_operator(digest, bad, pub));
    TEST_ASSERT_EQUAL_UINT32(2u, count_cmd(TFW_ELE_SIGN_VERIFY));
}

void test_random_comes_from_the_enclave(void)
{
    uint8_t a[32], b[32], zero[32];

    memset(zero, 0, sizeof zero);
    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_random(a, sizeof a));
    TEST_ASSERT_EQUAL_UINT32(32u, tfw_imx95_ele_model_get()->random_bytes);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_GET_RANDOM));
    TEST_ASSERT_TRUE(memcmp(a, zero, sizeof a) != 0);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_random(b, sizeof b));
    TEST_ASSERT_EQUAL_UINT32(64u, tfw_imx95_ele_model_get()->random_bytes);
    TEST_ASSERT_TRUE(memcmp(a, b, sizeof a) != 0);
}

void test_algorithms_is_es256_only(void)
{
    up();
    TEST_ASSERT_EQUAL_HEX16(TFW_ALGBIT_ECDSA_P256_SHA256, tfw_crypto_algorithms());
}

void test_counter_and_hmac_are_unsupported(void)
{
    uint8_t out[32], digest[32];
    uint32_t ctr = 0u;

    memset(digest, 0, sizeof digest);
    up();
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_counter(0u, &ctr));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_hmac(0u, digest, sizeof digest, out));
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
}

void test_verify_image_accepts_the_pinned_key(void)
{
    uint8_t digest[32], sig[64];

    image_signed(digest, sig);
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_image(digest, sig));
    /* One message, the verify, under the slot's key. */
    TEST_ASSERT_EQUAL_UINT32(before + 1u, log_n);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));
    TEST_ASSERT_EQUAL_MEMORY(tfw_boot_p256_key, tfw_ele_provider_dma()->peer, 64u);
}

void test_verify_image_refuses_a_changed_digest(void)
{
    uint8_t digest[32], sig[64];

    image_signed(digest, sig);
    digest[0] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    /* The enclave's verdict, not a refusal before it was asked. */
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));
}

void test_verify_image_refuses_a_key_that_is_not_the_pin(void)
{
    uint8_t digest[32], sig[64];

    /* The signature is good under the slot's key; the pin names another. */
    image_signed(digest, sig);
    sign_as("another key", digest, tfw_boot_p256_key, sig);
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
}

void test_verify_image_refuses_an_erased_key_or_block(void)
{
    uint8_t digest[32], sig[64], key[64];

    image_signed(digest, sig);
    memcpy(key, tfw_boot_p256_key, sizeof key);
    uint32_t before = log_n;

    /* An erased slot, under a pin that names it. */
    memset(tfw_boot_p256_key, 0xFF, sizeof tfw_boot_p256_key);
    pin(tfw_boot_p256_key);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    memcpy(tfw_boot_p256_key, key, sizeof key);
    memset(block, 0xFF, sizeof block);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    /* The right pin in a block whose CRC does not hold. */
    pin(key);
    block[TFW_BOOT_EE_O_CRC] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    pin(key);
    nvm_status = TFW_ERR_RANGE;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    TEST_ASSERT_EQUAL_UINT32(before, log_n);
    nvm_status = TFW_OK;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_image(digest, sig));
}

void test_verify_image_fails_closed_on_an_enclave_error(void)
{
    uint8_t digest[32], sig[64];

    image_signed(digest, sig);
    fail_cmd = TFW_ELE_SIGN_VERIFY;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));

    /* The enclave not up: refused, with no key loaded and nothing sent. */
    fail_cmd = 0u;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_ele_provider_init_on(0u));
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, tfw_ele_provider_dma()->peer,
                                 sizeof tfw_ele_provider_dma()->peer);
}

void test_enclave_error_fails_closed(void)
{
    uint8_t digest[32], sig[64], pub[64], rnd[16], zero[64];
    uint8_t alg = 0u;

    memset(zero, 0, sizeof zero);
    digest_of("fail closed", digest);

    /* A failed key generate leaves the provider down. */
    fail_cmd = TFW_ELE_KEY_GENERATE;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_ele_provider_init_on(MU));
    reports_no_tier();
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_crypto_pubkey(pub));
    memset(sig, 0xA5, sizeof sig);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_MEMORY(zero, sig, sizeof sig);

    /* Up, then each enclave call that fails gives an error and no data. */
    fail_cmd = 0u;
    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));

    fail_cmd = TFW_ELE_SIGN_GENERATE;
    memset(sig, 0xA5, sizeof sig);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_MEMORY(zero, sig, sizeof sig);

    fail_cmd = TFW_ELE_GET_RANDOM;
    memset(rnd, 0xA5, sizeof rnd);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_random(rnd, sizeof rnd));
    TEST_ASSERT_EQUAL_MEMORY(zero, rnd, sizeof rnd);
    /* No byte the enclave wrote before failing stays in the DMA buffer. */
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, tfw_ele_provider_dma()->rnd,
                                 sizeof tfw_ele_provider_dma()->rnd);

    fail_cmd = 0u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));
    fail_cmd = TFW_ELE_SIGN_VERIFY;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_operator(digest, sig, pub));
}

void test_no_persistent_key_is_requested(void)
{
    up();
    TEST_ASSERT_EQUAL_UINT32(1u, gen_count);
    TEST_ASSERT_EQUAL_UINT32(TFW_ELE_LIFETIME_VOLATILE, gen_lifetime);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_PUB_KEY_EXPORT));
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_imx95_ele_model_get()->refused);
}

void test_tier_is_soc_enclave(void)
{
    TEST_ASSERT_EQUAL(5, TFW_CRYPTO_SOC_ENCLAVE);
    up();
    TEST_ASSERT_EQUAL(TFW_CRYPTO_SOC_ENCLAVE, tfw_crypto_tier());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_refuses_a_zero_base_and_sends_nothing);
    RUN_TEST(test_sign_verifies_under_the_provider_pubkey);
    RUN_TEST(test_changed_message_does_not_verify);
    RUN_TEST(test_verify_operator_accepts_good_refuses_bad);
    RUN_TEST(test_random_comes_from_the_enclave);
    RUN_TEST(test_algorithms_is_es256_only);
    RUN_TEST(test_counter_and_hmac_are_unsupported);
    RUN_TEST(test_verify_image_accepts_the_pinned_key);
    RUN_TEST(test_verify_image_refuses_a_changed_digest);
    RUN_TEST(test_verify_image_refuses_a_key_that_is_not_the_pin);
    RUN_TEST(test_verify_image_refuses_an_erased_key_or_block);
    RUN_TEST(test_verify_image_fails_closed_on_an_enclave_error);
    RUN_TEST(test_enclave_error_fails_closed);
    RUN_TEST(test_no_persistent_key_is_requested);
    RUN_TEST(test_tier_is_soc_enclave);
    return UNITY_END();
}
