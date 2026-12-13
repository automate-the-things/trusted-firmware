/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 ELS driver (src/hal/cortex-m/mcxn94x/els.c, row #426 slice 3)
 * against the register model of the block,
 * test/model/cortex-m/mcxn94x/els_model.h, with no crypto hooks: each
 * command's outputs are the model's fixed patterns.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "els.h"
#include "els_regs.h"
#include "els_model.h"

#define DUK           0u   /* the model's derivation key slot */
#define KG            3u   /* a key-generation source */
#define PRIV          4u   /* a P-256 private key */

#define KP_DERIVED (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UKGSRC)
#define KP_SIGN    (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UECSG)

/* ---- helpers ------------------------------------------------------------ */

static uint8_t pub[TFW_ELS_P256_PUB_LEN];
static uint8_t sig[TFW_ELS_P256_SIG_LEN];
static uint8_t digest[TFW_ELS_DIGEST_LEN];
static uint8_t ckdf_data[TFW_ELS_CKDF_DATA_LEN];
static uint8_t hkdf_data[TFW_ELS_HKDF_DATA_LEN];
static uint8_t canary[64];

void setUp(void)
{
    size_t i;

    memset(els, 0, sizeof els);
    refclk = ahbset2 = 0u;
    nlog = ncmd = ndma = 0;
    pending = 0;
    err_cmd = hang_cmd = 0;
    *ks(DUK) = TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UDUK |
               TFW_ELS_KP_UCKDF | TFW_ELS_KP_UHKDF;
    *ks(KG) = KP_DERIVED;
    memset(pub, 0xEE, sizeof pub);
    memset(sig, 0xEE, sizeof sig);
    for (i = 0; i < sizeof digest; i++) {
        digest[i] = (uint8_t)i;
    }
    memset(canary, 0xC5, sizeof canary);
    map(pub, sizeof pub);
    map(sig, sizeof sig);
    map(digest, sizeof digest);
    map(ckdf_data, sizeof ckdf_data);
    map(hkdf_data, sizeof hkdf_data);
    map(canary, sizeof canary);
}

void tearDown(void) {}

/* The register writes from the first access after `from` to the ELS_CTRL
 * write that starts the command, ELS_STATUS reads left out. */
static size_t writes(size_t from, uintptr_t *out, size_t max)
{
    size_t i, n = 0;

    for (i = from; i < nlog; i++) {
        if (log_[i] == A(TFW_ELS_STATUS_OFF)) {
            continue;
        }
        TEST_ASSERT_TRUE(n < max);
        out[n++] = log_[i];
        if (log_[i] == A(TFW_ELS_CTRL_OFF)) {
            break;
        }
    }
    return n;
}

static void assert_sequence(const uintptr_t *want, size_t n)
{
    uintptr_t got[16];
    size_t i, len = writes(0, got, 16);

    TEST_ASSERT_EQUAL_size_t(n, len);
    for (i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL_HEX32((uint32_t)want[i], (uint32_t)got[i]);
    }
}

static void assert_zero(const uint8_t *p, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL_HEX8(0u, p[i]);
    }
}

static void assert_last_is_delete_of(uint32_t slot)
{
    const cmd_t *c;

    TEST_ASSERT_TRUE(ncmd >= 2u);
    c = &cmds[ncmd - 1u];
    TEST_ASSERT_EQUAL_UINT32(TFW_ELS_CMD_KDELETE, cmd_of(c));
    TEST_ASSERT_EQUAL_UINT32(slot, c->kidx0);
    TEST_ASSERT_EQUAL_HEX32(0u, *ks(slot));
    TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_ELS_STATUS_OFF) & (TFW_ELS_STATUS_ERR | TFW_ELS_STATUS_BUSY));
}

/* ---- tests -------------------------------------------------------------- */

static void test_enable_opens_the_clocks_then_enables(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_els_enable());
    TEST_ASSERT_EQUAL_HEX32(TFW_ELS_REF_CLK_GDET_EN | TFW_ELS_REF_CLK_TRNG_EN, refclk);
    TEST_ASSERT_EQUAL_HEX32(1u << 18, ahbset2);
    TEST_ASSERT_EQUAL_HEX32(TFW_ELS_CTRL_EN, R(TFW_ELS_CTRL_OFF));
    TEST_ASSERT_EQUAL_HEX32(A_REFCLK_SET, (uint32_t)log_[0]);
    TEST_ASSERT_EQUAL_HEX32(A_AHBCLKSET2, (uint32_t)log_[1]);
    TEST_ASSERT_EQUAL_HEX32(A(TFW_ELS_CTRL_OFF), (uint32_t)log_[2]);
    TEST_ASSERT_EQUAL_size_t(0u, ncmd);
}

static void test_ckdf_sequence(void)
{
    const uintptr_t want[] = { A(TFW_ELS_KIDX0_OFF), A(TFW_ELS_KIDX1_OFF), A(TFW_ELS_KPROPIN_OFF),
                               A(TFW_ELS_DMA_SRC0_OFF), A(TFW_ELS_CMDCFG0_OFF), A(TFW_ELS_CTRL_OFF) };

    TEST_ASSERT_EQUAL(TFW_OK, tfw_els_kdf(TFW_ELS_KDF_CKDF, DUK, 5u, KP_DERIVED, ckdf_data));
    assert_sequence(want, sizeof want / sizeof want[0]);
    TEST_ASSERT_EQUAL_size_t(1u, ncmd);
    TEST_ASSERT_EQUAL_HEX32(CTRL_RUN(16u), cmds[0].ctrl);
    TEST_ASSERT_EQUAL_HEX32(0u, cmds[0].cfg);
    TEST_ASSERT_EQUAL_UINT32(DUK, cmds[0].kidx0);
    TEST_ASSERT_EQUAL_UINT32(5u, cmds[0].kidx1);
    TEST_ASSERT_EQUAL_HEX32(KP_DERIVED, cmds[0].kpropin);
    TEST_ASSERT_EQUAL_HEX32((uint32_t)(uintptr_t)ckdf_data, cmds[0].src0);
    TEST_ASSERT_EQUAL_HEX32(KP_DERIVED, *ks(5u));
}

static void test_hkdf_sequence(void)
{
    const uintptr_t want[] = { A(TFW_ELS_KIDX0_OFF), A(TFW_ELS_KIDX1_OFF), A(TFW_ELS_KPROPIN_OFF),
                               A(TFW_ELS_DMA_SRC0_OFF), A(TFW_ELS_CMDCFG0_OFF), A(TFW_ELS_CTRL_OFF) };

    TEST_ASSERT_EQUAL(TFW_OK, tfw_els_kdf(TFW_ELS_KDF_HKDF, DUK, 6u, KP_DERIVED, hkdf_data));
    assert_sequence(want, sizeof want / sizeof want[0]);
    TEST_ASSERT_EQUAL_HEX32(CTRL_RUN(17u), cmds[0].ctrl);
    TEST_ASSERT_EQUAL_HEX32(0u, cmds[0].cfg);
    TEST_ASSERT_EQUAL_HEX32((uint32_t)(uintptr_t)hkdf_data, cmds[0].src0);
    TEST_ASSERT_EQUAL_HEX32(KP_DERIVED, *ks(6u));
}

static void test_keygen_sequence_returns_the_public_key(void)
{
    const uintptr_t want[] = { A(TFW_ELS_KIDX0_OFF), A(TFW_ELS_KIDX1_OFF), A(TFW_ELS_KPROPIN_OFF),
                               A(TFW_ELS_DMA_RES0_OFF), A(TFW_ELS_CMDCFG0_OFF), A(TFW_ELS_CTRL_OFF) };

    TEST_ASSERT_EQUAL(TFW_OK, tfw_els_keygen(KG, KP_SIGN, pub));
    assert_sequence(want, sizeof want / sizeof want[0]);
    TEST_ASSERT_EQUAL_HEX32(CTRL_RUN(8u), cmds[0].ctrl);
    TEST_ASSERT_EQUAL_HEX32(0u, cmds[0].cfg);
    TEST_ASSERT_EQUAL_UINT32(KG, cmds[0].kidx0);
    TEST_ASSERT_EQUAL_HEX32(KP_SIGN, cmds[0].kpropin);
    TEST_ASSERT_EQUAL_HEX32((uint32_t)(uintptr_t)pub, cmds[0].res0);
    TEST_ASSERT_EQUAL_HEX8(0xA0u, pub[0]);
    TEST_ASSERT_EQUAL_HEX8(0xA0u + 63u, pub[63]);
    TEST_ASSERT_EQUAL_HEX32(KP_SIGN, *ks(KG));
}

static void test_sign_sequence(void)
{
    const uintptr_t want[] = { A(TFW_ELS_KIDX0_OFF), A(TFW_ELS_DMA_SRC0_OFF), A(TFW_ELS_DMA_SRC0_LEN_OFF),
                               A(TFW_ELS_DMA_RES0_OFF), A(TFW_ELS_CMDCFG0_OFF), A(TFW_ELS_CTRL_OFF) };

    *ks(PRIV) = KP_SIGN;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_els_sign(PRIV, digest, sig));
    assert_sequence(want, sizeof want / sizeof want[0]);
    TEST_ASSERT_EQUAL_HEX32(CTRL_RUN(4u), cmds[0].ctrl);
    TEST_ASSERT_EQUAL_HEX32(0u, cmds[0].cfg);
    TEST_ASSERT_EQUAL_UINT32(PRIV, cmds[0].kidx0);
    TEST_ASSERT_EQUAL_UINT32(32u, cmds[0].src0_len);
    TEST_ASSERT_EQUAL_HEX32((uint32_t)(uintptr_t)digest, cmds[0].src0);
    TEST_ASSERT_EQUAL_HEX32((uint32_t)(uintptr_t)sig, cmds[0].res0);
    TEST_ASSERT_EQUAL_HEX8(0x5Au, sig[0]);
    TEST_ASSERT_EQUAL_HEX8(31u ^ 0x5Au, sig[63]);
    TEST_ASSERT_EQUAL_HEX32(KP_SIGN, *ks(PRIV));
}

static void test_delete_sequence_touches_no_memory(void)
{
    const uintptr_t want[] = { A(TFW_ELS_KIDX0_OFF), A(TFW_ELS_CMDCFG0_OFF), A(TFW_ELS_CTRL_OFF) };
    uint8_t before[sizeof canary];
    size_t i;

    *ks(PRIV) = KP_SIGN;
    R(TFW_ELS_DMA_SRC0_OFF) = 0x1111u;
    R(TFW_ELS_DMA_RES0_OFF) = 0x2222u;
    memcpy(before, canary, sizeof canary);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_els_delete(PRIV));
    assert_sequence(want, sizeof want / sizeof want[0]);
    TEST_ASSERT_EQUAL_HEX32(CTRL_RUN(11u), cmds[0].ctrl);
    TEST_ASSERT_EQUAL_HEX32(0u, cmds[0].cfg);
    TEST_ASSERT_EQUAL_UINT32(PRIV, cmds[0].kidx0);
    TEST_ASSERT_EQUAL_HEX32(0u, *ks(PRIV));
    /* no DMA register named, so ELS reaches no RAM; the driver wrote none */
    TEST_ASSERT_EQUAL_HEX32(0x1111u, R(TFW_ELS_DMA_SRC0_OFF));
    TEST_ASSERT_EQUAL_HEX32(0x2222u, R(TFW_ELS_DMA_RES0_OFF));
    TEST_ASSERT_EQUAL_MEMORY(before, canary, sizeof canary);
    for (i = 0; i < nlog; i++) {
        TEST_ASSERT_TRUE(log_[i] != A(TFW_ELS_DMA_SRC0_OFF) && log_[i] != A(TFW_ELS_DMA_RES0_OFF) &&
                         log_[i] != A(TFW_ELS_DMA_SRC0_LEN_OFF));
    }
    /* the other slots are left */
    TEST_ASSERT_EQUAL_HEX32(KP_DERIVED, *ks(KG));
}

static void test_kdf_error_deletes_the_slot(void)
{
    err_cmd = TFW_ELS_CMD_CKDF;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_els_kdf(TFW_ELS_KDF_CKDF, DUK, 5u, KP_DERIVED, ckdf_data));
    assert_last_is_delete_of(5u);
    TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_ELS_ERR_STATUS_OFF));
}

static void test_kdf_timeout_deletes_the_slot(void)
{
    hang_cmd = TFW_ELS_CMD_HKDF;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_els_kdf(TFW_ELS_KDF_HKDF, DUK, 5u, KP_DERIVED, hkdf_data));
    assert_last_is_delete_of(5u);
}

static void test_keygen_error_deletes_the_slot(void)
{
    err_cmd = TFW_ELS_CMD_KEYGEN;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_els_keygen(KG, KP_SIGN, pub));
    assert_last_is_delete_of(KG);
    assert_zero(pub, sizeof pub);
}

static void test_keygen_timeout_deletes_the_slot(void)
{
    hang_cmd = TFW_ELS_CMD_KEYGEN;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_els_keygen(KG, KP_SIGN, pub));
    assert_last_is_delete_of(KG);
    assert_zero(pub, sizeof pub);
}

static void test_sign_error_deletes_the_slot(void)
{
    *ks(PRIV) = KP_SIGN;
    err_cmd = TFW_ELS_CMD_ECSIGN;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_els_sign(PRIV, digest, sig));
    assert_last_is_delete_of(PRIV);
    assert_zero(sig, sizeof sig);
}

static void test_sign_timeout_deletes_the_slot(void)
{
    *ks(PRIV) = KP_SIGN;
    hang_cmd = TFW_ELS_CMD_ECSIGN;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_els_sign(PRIV, digest, sig));
    assert_last_is_delete_of(PRIV);
    assert_zero(sig, sizeof sig);
}

/* A slot ELS refuses to use is an error bit too: signing with a key that may
 * only derive leaves nothing behind. */
static void test_sign_with_a_wrong_slot_is_an_error(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_els_sign(KG, digest, sig));
    assert_last_is_delete_of(KG);
}

static void test_enable_timeout_and_error(void)
{
    R(TFW_ELS_STATUS_OFF) = TFW_ELS_STATUS_BUSY;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_els_enable());
    R(TFW_ELS_STATUS_OFF) = TFW_ELS_STATUS_ERR;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_els_enable());
    step();   /* the model applies the driver's ERR_CLR write */
    TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_ELS_STATUS_OFF));
}

static void test_bad_arguments_touch_no_register(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_delete(TFW_ELS_SLOTS));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_keygen(TFW_ELS_SLOTS, KP_SIGN, pub));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_keygen(KG, KP_SIGN, NULL));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_sign(TFW_ELS_SLOTS, digest, sig));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_sign(PRIV, NULL, sig));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_kdf(TFW_ELS_KDF_CKDF, DUK, DUK, KP_DERIVED, ckdf_data));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_kdf(TFW_ELS_KDF_CKDF, DUK, TFW_ELS_SLOTS, KP_DERIVED, ckdf_data));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_kdf((tfw_els_kdf_t)2, DUK, 5u, KP_DERIVED, ckdf_data));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_els_kdf(TFW_ELS_KDF_CKDF, DUK, 5u, KP_DERIVED, NULL));
    TEST_ASSERT_EQUAL_size_t(0u, nlog);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_enable_opens_the_clocks_then_enables);
    RUN_TEST(test_ckdf_sequence);
    RUN_TEST(test_hkdf_sequence);
    RUN_TEST(test_keygen_sequence_returns_the_public_key);
    RUN_TEST(test_sign_sequence);
    RUN_TEST(test_delete_sequence_touches_no_memory);
    RUN_TEST(test_kdf_error_deletes_the_slot);
    RUN_TEST(test_kdf_timeout_deletes_the_slot);
    RUN_TEST(test_keygen_error_deletes_the_slot);
    RUN_TEST(test_keygen_timeout_deletes_the_slot);
    RUN_TEST(test_sign_error_deletes_the_slot);
    RUN_TEST(test_sign_timeout_deletes_the_slot);
    RUN_TEST(test_sign_with_a_wrong_slot_is_an_error);
    RUN_TEST(test_enable_timeout_and_error);
    RUN_TEST(test_bad_arguments_touch_no_register);
    return UNITY_END();
}
