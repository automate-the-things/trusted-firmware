/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The RP2350's half of UDS provisioning (src/hal/cortex-m/rp2350/prov_uds.c)
 * under src/caps/provision_uds.c, over the models of the OTP block and the
 * generator (test/model/cortex-m/rp2350/otp_model.h, trng_model.h). What it
 * wrote is read back with tfw-boot's own code, boot_otp.c. The write itself is
 * tested in boot/hal/cortex-m/rp2350/test/test_boot_rp2350_otp_prov.c.
 *
 * test/mock/cdi_residue.c stands in for src/core/secure_zero.c.
 *
 * Nothing here reaches a part: every register and row is the model's.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "boot_cdi.h"
#include "caps/provision.h"
#include "caps/provision_uds.h"
#include "cdi_residue.h"
#include "crypto/deviceid_p256.h"
#include "otp_model.h"
#include "prov_uds.h"
#include "rp_otp_calc.h"
#include "soc_regs.h"
#include "tfw/boot.h"
#include "tfw/hal.h"
#include "trng_model.h"

#define PAGE_FIRST 0xF00u
#define PAGE_ROWS  64u
#define LOCK0      0xFF8u
#define LOCK1      0xFF9u
#define IS_WRITE   0x10000u

/* The bits a run programs before the last lock: the first lock's 4 in 3
 * copies, then each bit of 16 rows once in the row or in its complement. */
#define BITS_CLOSED 12u
#define BITS_WHOLE  (BITS_CLOSED + 16u * 24u)

#define SLOT 0u

/* ---- What the seam's other half and the port supply */

/* No operator key: an erased platform block. */
tfw_status_t tfw_hal_nvm_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    (void)addr;
    memset(buf, 0xFF, len);
    return TFW_OK;
}

tfw_status_t tfw_prov_uds_store_block(const uint8_t block[TFW_BOOT_EE_BLOCK_LEN])
{
    (void)block;
    TEST_FAIL_MESSAGE("there is no key to bind");
    return TFW_ERR_INTERNAL;
}

volatile uint32_t *tfw_cm_model_reg(uint32_t addr)
{
    volatile uint32_t *reg = rp_trng_reg(addr);

    if (reg == NULL) {
        reg = rp_otp_reg(addr);
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(reg, "a register neither model holds");
    return reg;
}

/* ---- The part */

static void restart(void)
{
    rp_otp_reset();
    rp_trng_power_up();
    tfw_residue_reset();
}

static void new_part(void)
{
    rp_otp_blank();
    restart();
}

void setUp(void)
{
    new_part();
}

void tearDown(void)
{
}

static void write_raw(uint32_t row, uint32_t value)
{
    int (*fn)(uint8_t *, uint32_t, uint32_t) =
        (int (*)(uint8_t *, uint32_t, uint32_t))tfw_rp_rom_func(0x414Fu);

    TEST_ASSERT_EQUAL_INT(RP_OTP_OK, fn((uint8_t *)&value, sizeof value, row | IS_WRITE));
}

typedef struct {
    uint32_t row[PAGE_ROWS + 2u]; /* the page, LOCK0, LOCK1 */
} rows_t;

static rows_t rows_now(void)
{
    rows_t   now;
    uint32_t i;

    for (i = 0u; i < PAGE_ROWS; i++) {
        now.row[i] = rp_otp_row(PAGE_FIRST + i);
    }
    now.row[PAGE_ROWS] = rp_otp_row(LOCK0);
    now.row[PAGE_ROWS + 1u] = rp_otp_row(LOCK1);
    return now;
}

static void assert_rows(const rows_t *want)
{
    rows_t now = rows_now();

    TEST_ASSERT_EQUAL_HEX32_ARRAY(want->row, now.row, PAGE_ROWS + 2u);
}

/* The first 32 bytes of the generator's blocks since rp_trng_power_up. */
static void first_drawn(uint8_t uds[32])
{
    uint32_t i, word;

    for (i = 0u; i < 8u; i++) {
        word = rp_trng_word(i / RP_TRNG_WORDS, i % RP_TRNG_WORDS);
        memcpy(&uds[4u * i], &word, sizeof word);
    }
}

/* PROV_GENKEY on a part where it must refuse: nothing drawn or written. */
static void assert_genkey_refused(tfw_status_t status)
{
    uint8_t  pub[64];
    rows_t   before = rows_now();
    uint32_t started = rp_trng_started();

    TEST_ASSERT_EQUAL(status, tfw_prov_genkey(SLOT, pub));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(started, rp_trng_started(), "nothing is drawn");
    assert_rows(&before);
}

/* After a restart: the point of the seed tfw-boot derives from the page. */
static void boot_stage_point(uint8_t pub[64])
{
    uint8_t seed[TFW_BOOT_SEED_LEN];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_device_seed(seed));
    TEST_ASSERT_TRUE(tfw_deviceid_p256_public(seed, pub));
}

/* A part whose power went after `bits` of PROV_GENKEY's write, back on. */
static void genkey_cut_after(uint32_t bits)
{
    uint8_t pub[64];

    rp_otp_cut_after(bits);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_prov_genkey(SLOT, pub));
    TEST_ASSERT_FALSE(rp_otp_powered());
    restart();
}

/* ---- PROV_GENKEY and PROV_PUBKEY */

static void test_the_point_is_the_one_the_boot_stage_derives(void)
{
    uint8_t answered[64], read[64], derived[64];

    TEST_ASSERT_FALSE(tfw_prov_uds_present());
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_prov_pubkey(SLOT, read));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_prov_genkey(SLOT, answered));
    TEST_ASSERT_TRUE(tfw_prov_uds_present());
    TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, rp_otp_row(LOCK1));

    restart();
    TEST_ASSERT_TRUE(tfw_prov_uds_present());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_prov_pubkey(SLOT, read));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(answered, read, sizeof read);
    boot_stage_point(derived);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(answered, derived, sizeof derived);
}

static void test_a_second_write_is_refused_before_anything_is_drawn(void)
{
    uint8_t pub[64];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_prov_genkey(SLOT, pub));
    assert_genkey_refused(TFW_ERR_PROTECTED_REGION);
    restart();
    assert_genkey_refused(TFW_ERR_PROTECTED_REGION);
}

static void test_a_torn_page_is_refused_before_anything_is_drawn(void)
{
    uint8_t uds[32], pub[64];
    rows_t  before;

    genkey_cut_after(BITS_WHOLE - 1u);
    before = rows_now();
    assert_genkey_refused(TFW_ERR_NO_SLOT);
    TEST_ASSERT_FALSE(tfw_prov_uds_present());
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_prov_pubkey(SLOT, pub));

    /* Nor by the two halves on their own. */
    first_drawn(uds);
    TEST_ASSERT_EQUAL(TFW_ERR_NO_SLOT, tfw_prov_uds_burn(uds));
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, tfw_rp_prov_finish());
    assert_rows(&before);
}

static void test_a_generator_that_fails_its_check_writes_nothing(void)
{
    uint8_t pub[64];
    rows_t  blank = rows_now();

    rp_trng_script(0u, RP_TRNG_CRNGT);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_prov_genkey(SLOT, pub));
    rp_trng_script(1u, RP_TRNG_NEVER_ENDS);
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_prov_genkey(SLOT, pub));
    assert_rows(&blank);
    TEST_ASSERT_FALSE(tfw_prov_uds_present());
}

/* ---- The last lock */

static void
test_a_power_loss_between_the_write_and_the_last_lock_is_finished_by_the_next_start(void)
{
    uint32_t copies;
    uint8_t  pub[64], derived[64];
    rows_t   want;

    for (copies = 0u; copies < 2u; copies++) {
        new_part();
        genkey_cut_after(BITS_WHOLE + copies);

        /* It holds a secret, and a page that is not yet locked gives no point. */
        TEST_ASSERT_TRUE(tfw_prov_uds_present());
        assert_genkey_refused(TFW_ERR_PROTECTED_REGION);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_prov_pubkey(SLOT, pub));

        want = rows_now();
        want.row[PAGE_ROWS + 1u] = 0x3D3D3Du;
        TEST_ASSERT_EQUAL(TFW_OK, tfw_rp_prov_finish());
        assert_rows(&want);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, rp_trng_started(), "nothing is drawn");

        TEST_ASSERT_EQUAL(TFW_OK, tfw_prov_pubkey(SLOT, pub));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_rp_prov_finish());
        assert_rows(&want);
        restart();
        boot_stage_point(derived);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(pub, derived, sizeof derived);
    }
}

static void test_the_finish_never_writes_a_page_without_a_secret(void)
{
    rows_t before = rows_now();

    TEST_ASSERT_EQUAL(TFW_OK, tfw_rp_prov_finish());
    assert_rows(&before);

    /* Closed by a run that lost its power before the secret. */
    genkey_cut_after(BITS_CLOSED);
    before = rows_now();
    TEST_ASSERT_EQUAL_HEX32(0x3C3C3Cu, before.row[PAGE_ROWS + 1u]);
    TEST_ASSERT_FALSE(tfw_prov_uds_present());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_rp_prov_finish());
    assert_rows(&before);
    TEST_ASSERT_EQUAL_UINT32(0u, rp_trng_started());

    /* A lock word of another use. */
    new_part();
    write_raw(LOCK0, 1u);
    restart();
    before = rows_now();
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, tfw_rp_prov_finish());
    assert_rows(&before);
}

/* ---- The part's half on its own */

static void test_a_burn_is_refused_on_a_page_that_holds_a_secret(void)
{
    uint8_t uds[32], pub[64];
    rows_t  before;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_prov_genkey(SLOT, pub));
    before = rows_now();
    first_drawn(uds);
    TEST_ASSERT_EQUAL(TFW_ERR_NO_SLOT, tfw_prov_uds_burn(uds));
    assert_rows(&before);
}

static void test_an_hmac_the_part_cannot_make_is_refused(void)
{
    static const uint8_t msg[1] = { 0u };
    uint8_t              uds[32], out[32];

    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_prov_uds_hmac(msg, sizeof msg, out));
    first_drawn(uds);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_prov_uds_burn(uds));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_prov_uds_hmac(msg, sizeof msg, out));
    /* Longer than the length tfw_hmac_sha256 takes: refused, not cut short. */
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_prov_uds_hmac(msg, (size_t)UINT16_MAX + 1u, out));
}

/* Zeroes more of the stack than tfw_residue_snapshot() copies, so what the
 * test itself compared is not taken for the next half's. */
static __attribute__((noinline)) void wipe_stack(void)
{
    volatile uint8_t window[24576];
    size_t           i;

    for (i = 0u; i < sizeof window; i++) {
        window[i] = 0u;
    }
}

/* Each half clears its own copy last, and leaves none under its caller. */
static void test_no_copy_of_the_secret_is_left(void)
{
    static const uint8_t msg[1] = { 0u };
    uint8_t              uds[32], want[32], out[32];
    tfw_status_t         st;

    first_drawn(want);
    wipe_stack();
    st = tfw_prov_uds_random(uds);
    tfw_residue_snapshot();
    TEST_ASSERT_EQUAL(TFW_OK, st);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, uds, sizeof uds);
    TEST_ASSERT_TRUE(tfw_residue_last_cleared(0u, 32u, uds, 32u));
    TEST_ASSERT_FALSE(tfw_residue_on_stack(uds, 32u));

    tfw_residue_reset();
    wipe_stack();
    st = tfw_prov_uds_burn(uds);
    tfw_residue_snapshot();
    TEST_ASSERT_EQUAL(TFW_OK, st);
    TEST_ASSERT_TRUE(tfw_residue_last_cleared(0u, 32u, uds, 32u));
    TEST_ASSERT_FALSE(tfw_residue_on_stack(uds, 32u));

    tfw_residue_reset();
    wipe_stack();
    st = tfw_prov_uds_hmac(msg, sizeof msg, out);
    tfw_residue_snapshot();
    TEST_ASSERT_EQUAL(TFW_OK, st);
    TEST_ASSERT_TRUE(tfw_residue_last_cleared(0u, 32u, uds, 32u));
    TEST_ASSERT_FALSE(tfw_residue_on_stack(uds, 32u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_point_is_the_one_the_boot_stage_derives);
    RUN_TEST(test_a_second_write_is_refused_before_anything_is_drawn);
    RUN_TEST(test_a_torn_page_is_refused_before_anything_is_drawn);
    RUN_TEST(test_a_generator_that_fails_its_check_writes_nothing);
    RUN_TEST(test_a_power_loss_between_the_write_and_the_last_lock_is_finished_by_the_next_start);
    RUN_TEST(test_the_finish_never_writes_a_page_without_a_secret);
    RUN_TEST(test_a_burn_is_refused_on_a_page_that_holds_a_secret);
    RUN_TEST(test_an_hmac_the_part_cannot_make_is_refused);
    RUN_TEST(test_no_copy_of_the_secret_is_left);
    return UNITY_END();
}
