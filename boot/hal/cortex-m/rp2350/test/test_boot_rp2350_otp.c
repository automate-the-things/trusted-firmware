/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * DICE layer 0 on the RP2350: tfw-boot's read of the device secret's OTP page
 * and the lock behind it (boot/hal/cortex-m/rp2350/rp_otp.c and boot_otp.c),
 * over the model of the OTP block (test/model/cortex-m/rp2350/otp_model.h).
 *
 * The UDS and the two pinned results are those of
 * test/unit/boot/test_boot_cdi_soft_uds.c, so both tiers derive alike from one
 * UDS. test/mock/cdi_residue.c stands in for src/core/secure_zero.c, and
 * tfw_rp_rom_func is wrapped, so a test can take otp_access away.
 *
 * Nothing here reaches a part: every register and row is the model's.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "boot_cdi.h"
#include "cdi_residue.h"
#include "otp_model.h"
#include "rp_otp.h"
#include "rp_otp_calc.h"
#include "soc_regs.h"
#include "tfw/boot.h"

#define PAGE_FIRST 0xF00u /* page 60 */
#define PAGE_LAST  0xF3Fu
#define COMPLEMENT 0xF20u
#define ROWS       16u
#define ROW_BITS   24u

typedef int (*otp_access_fn)(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags);

static const uint8_t kUds[2u * ROWS] = {
    0x63, 0x64, 0x69, 0x5f, 0x73, 0x6f, 0x66, 0x74, 0x2e, 0x63, 0x20, 0x54, 0x45, 0x53, 0x54, 0x20,
    0x55, 0x44, 0x53, 0x2c, 0x20, 0x6e, 0x6f, 0x74, 0x20, 0x61, 0x20, 0x6b, 0x65, 0x79, 0x21, 0x21,
};

/* HMAC-SHA256(kUds, 0x20..0x3F) */
static const uint8_t kCdi[TFW_BOOT_MEASURE_LEN] = {
    0x09, 0xe1, 0xf8, 0xc5, 0x62, 0x30, 0xb9, 0xc6, 0xdb, 0xbb, 0xa5, 0xdb, 0xde, 0x7e, 0x0f, 0x27,
    0xd3, 0x67, 0x9e, 0x52, 0x6f, 0x59, 0xdf, 0x65, 0x5a, 0x77, 0x0d, 0x07, 0x04, 0x20, 0xc7, 0x9c,
};

/* HMAC-SHA256(kUds, TFW_DEVICEID_LABEL) */
static const uint8_t kSeed[TFW_BOOT_SEED_LEN] = {
    0xe3, 0x73, 0x84, 0xd3, 0x34, 0x46, 0x91, 0x7e, 0x78, 0x7b, 0xad, 0xdd, 0xa1, 0x51, 0x5b, 0xcd,
    0x75, 0x29, 0x46, 0xae, 0x66, 0x13, 0x43, 0xdb, 0xd5, 0xc9, 0xe1, 0x80, 0x91, 0x4d, 0x1e, 0xc4,
};

static const uint8_t kZero[32];

/* What the boot ROM's table gives for otp_access. */
static enum { ROM_HAS_IT, ROM_LACKS_IT, ROM_FAILS_AFTER_THE_READ } rom_otp_access;

uintptr_t __real_tfw_rp_rom_func(uint32_t code);
uintptr_t __wrap_tfw_rp_rom_func(uint32_t code);

/* Fills the buffer as a good read does and answers that it failed. */
static int otp_access_that_fails(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags)
{
    otp_access_fn fn = (otp_access_fn)__real_tfw_rp_rom_func(TFW_RP_ROM_OTP_ACCESS);

    TEST_ASSERT_EQUAL_INT(RP_OTP_OK, fn(buf, buf_len, row_and_flags));
    return RP_OTP_NOT_PERMITTED;
}

uintptr_t __wrap_tfw_rp_rom_func(uint32_t code)
{
    switch (rom_otp_access) {
    case ROM_LACKS_IT:
        return 0u;
    case ROM_FAILS_AFTER_THE_READ:
        return (uintptr_t)otp_access_that_fails;
    default:
        return __real_tfw_rp_rom_func(code);
    }
}

volatile uint32_t *tfw_cm_model_reg(uint32_t addr)
{
    volatile uint32_t *reg = rp_otp_reg(addr);

    TEST_ASSERT_NOT_NULL_MESSAGE(reg, "a register the OTP model does not hold");
    return reg;
}

void setUp(void)
{
    rom_otp_access = ROM_HAS_IT;
    rp_otp_blank();
    tfw_residue_reset();
}

void tearDown(void) {}

/* ---- The page, as provisioning leaves it */

static int otp_write(const void *buf, uint32_t len, uint32_t row_and_flags)
{
    uint32_t      copy[ROWS];
    otp_access_fn fn = (otp_access_fn)__real_tfw_rp_rom_func(TFW_RP_ROM_OTP_ACCESS);

    TEST_ASSERT_NOT_NULL(fn);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(sizeof copy, len);
    memcpy(copy, buf, len);
    return fn((uint8_t *)copy, len, row_and_flags | TFW_RP_OTP_IS_WRITE);
}

static void write_raw(uint32_t row, uint32_t value)
{
    TEST_ASSERT_EQUAL_INT(RP_OTP_OK, otp_write(&value, sizeof value, row));
}

static int write_uds(void)
{
    return otp_write(kUds, sizeof kUds, PAGE_FIRST | TFW_RP_OTP_IS_ECC);
}

/* The raw rows of the UDS, or their complements, as a raw read gives them. */
static void raw_rows(uint32_t raw[ROWS], uint32_t flip)
{
    uint32_t i;

    for (i = 0u; i < ROWS; i++) {
        raw[i] = rp_otp_row(PAGE_FIRST + i) ^ flip;
    }
}

/* Returns whether every row was written: a power cut stops it. */
static int provision(void)
{
    uint32_t rows[ROWS];

    if (write_uds() != RP_OTP_OK) {
        return 0;
    }
    raw_rows(rows, 0x00FFFFFFu);
    return otp_write(rows, sizeof rows, COMPLEMENT) == RP_OTP_OK && rp_otp_powered();
}

/* ---- What each boot must show */

static void measurement(uint8_t m[TFW_BOOT_MEASURE_LEN])
{
    uint8_t i;

    for (i = 0u; i < TFW_BOOT_MEASURE_LEN; i++) {
        m[i] = (uint8_t)(0x20u + i);
    }
}

/* The page is in this state, boots, gives no identity and is closed to both states, and no read
 * of it raised a bus fault: on the part that stops tfw-boot, or the chip
 * (RP2350-E17). */
static void assert_boots_unprovisioned(rp_otp_page_state_t state)
{
    uint8_t  m[TFW_BOOT_MEASURE_LEN], cdi[TFW_BOOT_MEASURE_LEN], seed[TFW_BOOT_SEED_LEN];
    uint8_t  read[TFW_RP_OTP_UDS_LEN];
    uint32_t before = rp_otp_faults();
    unsigned cleared;

    TEST_ASSERT_EQUAL(state, rp_otp_page_state(60u));
    memset(read, 0xA5, sizeof read);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, rp_otp_read_uds(60u, read));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kZero, read, sizeof read);

    measurement(m);
    memset(cdi, 0xA5, sizeof cdi);
    memset(seed, 0xA5, sizeof seed);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());
    TEST_ASSERT_EQUAL_HEX32(0xFu, TFW_RP_OTP_SW_LOCK(60u));
    cleared = tfw_residue_zero_calls();
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_boot_cdi_derive(m, cdi));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(cleared + 1u, tfw_residue_zero_calls(), "the UDS copy");
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_boot_cdi_device_seed(seed));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kZero, cdi, sizeof cdi);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kZero, seed, sizeof seed);
    TEST_ASSERT_EQUAL_UINT32(before, rp_otp_faults());
}

/* ---- The derivations */

static void test_the_device_seed_from_the_otp_page_is_the_pinned_one(void)
{
    uint8_t seed[TFW_BOOT_SEED_LEN];

    TEST_ASSERT_TRUE(provision());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_device_seed(seed));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kSeed, seed, sizeof seed);
    TEST_ASSERT_EQUAL_UINT32(0u, rp_otp_faults());
}

static void test_the_cdi_is_the_hmac_of_the_uds_over_the_measurement(void)
{
    uint8_t m[TFW_BOOT_MEASURE_LEN], cdi[TFW_BOOT_MEASURE_LEN];

    measurement(m);
    TEST_ASSERT_TRUE(provision());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_derive(m, cdi));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kCdi, cdi, sizeof cdi);
    TEST_ASSERT_EQUAL_UINT32(0u, rp_otp_faults());
}

/* ---- The lock */

static void test_after_init_neither_state_reads_the_page(void)
{
    static const rp_otp_state_t state[2] = { RP_OTP_SECURE, RP_OTP_NONSECURE };
    uint32_t i, row, before;

    TEST_ASSERT_TRUE(provision());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());

    for (i = 0u; i < 2u; i++) {
        rp_otp_run_as(state[i]);
        for (row = PAGE_FIRST; row <= PAGE_LAST; row++) {
            before = rp_otp_faults();
            (void)TFW_RP_OTP_RAW_GUARDED(row);
            TEST_ASSERT_EQUAL_UINT32(before + 1u, rp_otp_faults());
            (void)TFW_RP_OTP_ECC_GUARDED(row & ~1u);
            TEST_ASSERT_EQUAL_UINT32(before + 2u, rp_otp_faults());
        }
        /* The pages beside it are as they were. */
        before = rp_otp_faults();
        (void)TFW_RP_OTP_RAW_GUARDED(PAGE_FIRST - 1u);
        (void)TFW_RP_OTP_RAW_GUARDED(PAGE_LAST + 1u);
        TEST_ASSERT_EQUAL_UINT32(before, rp_otp_faults());
    }
}

static void test_the_page_is_closed_when_the_read_failed(void)
{
    /* Closed to Secure code before tfw-boot runs, open to Non-secure code. */
    TEST_ASSERT_TRUE(provision());
    TFW_RP_OTP_SW_LOCK(60u) = 0x3u;
    TEST_ASSERT_EQUAL_HEX32(0x3u, TFW_RP_OTP_SW_LOCK(60u));
    assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);

    /* A boot ROM that has no otp_access. */
    rp_otp_reset();
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_RP_OTP_SW_LOCK(60u));
    rom_otp_access = ROM_LACKS_IT;
    assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);

    /* One that fails with a whole UDS already in the buffer. */
    rp_otp_reset();
    rom_otp_access = ROM_FAILS_AFTER_THE_READ;
    assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);
}

/* ---- The three states of the page */

static void test_a_blank_page_boots_unprovisioned(void)
{
    assert_boots_unprovisioned(RP_OTP_PAGE_BLANK);
}

/* Power lost after any one bit of the provisioning but the last. */
static void test_a_torn_page_is_not_a_uds(void)
{
    /* A row and its complement set each of the 24 bits once. */
    const uint32_t bits = ROWS * ROW_BITS;
    uint32_t       cut;

    for (cut = 1u; cut < bits; cut++) {
        rp_otp_blank();
        rp_otp_cut_after(cut);
        TEST_ASSERT_FALSE(provision());
        rp_otp_reset();
        assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);
    }
}

static void test_a_wrong_complement_is_not_a_uds(void)
{
    uint32_t bad, i, rows[ROWS];

    for (bad = 0u; bad < ROWS; bad++) {
        rp_otp_blank();
        TEST_ASSERT_EQUAL_INT(RP_OTP_OK, write_uds());
        raw_rows(rows, 0x00FFFFFFu);
        rows[bad] &= rows[bad] - 1u; /* one set bit short */
        for (i = 0u; i < ROWS; i++) {
            write_raw(COMPLEMENT + i, rows[i]);
        }
        assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);
    }
}

/* A row whose complement matches and whose ECC does not hold, which a guarded
 * ECC read faults on. */
static void test_a_row_that_is_not_ecc_is_not_a_uds(void)
{
    uint32_t bad, i, rows[ROWS];

    for (bad = 0u; bad < ROWS; bad++) {
        rp_otp_blank();
        TEST_ASSERT_EQUAL_INT(RP_OTP_OK, write_uds());
        /* Two bits the row lacks: more than the ECC corrects. */
        rows[0] = ~rp_otp_row(PAGE_FIRST + bad) & 0x0000FFFFu;
        rows[1] = rows[0] & (rows[0] - 1u);
        rows[1] &= rows[1] - 1u;
        write_raw(PAGE_FIRST + bad, rp_otp_row(PAGE_FIRST + bad) | (rows[0] ^ rows[1]));
        raw_rows(rows, 0x00FFFFFFu);
        for (i = 0u; i < ROWS; i++) {
            write_raw(COMPLEMENT + i, rows[i]);
        }
        assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);
    }
}

/* The 32 rows of the page that hold neither half are blank or it is refused. */
static void test_a_page_with_another_row_written_is_not_a_uds(void)
{
    uint32_t i;

    for (i = 0u; i < ROWS; i++) {
        rp_otp_blank();
        TEST_ASSERT_TRUE(provision());
        write_raw(PAGE_FIRST + ROWS + i, 1u);
        assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);
        rp_otp_blank();
        TEST_ASSERT_TRUE(provision());
        write_raw(COMPLEMENT + ROWS + i, 1u);
        assert_boots_unprovisioned(RP_OTP_PAGE_REFUSED);
    }
}

/* The provisioning writes a row inverted when a bit of it was already set
 * (§13.6.1): the row is ECC as well. */
static void test_a_uds_row_written_inverted_is_read(void)
{
    uint8_t seed[TFW_BOOT_SEED_LEN];

    write_raw(PAGE_FIRST, 0x000004u); /* 0x6463 lacks bit 2 */
    TEST_ASSERT_TRUE(provision());
    TEST_ASSERT_EQUAL_HEX32(0xC00000u, rp_otp_row(PAGE_FIRST) & 0xC00000u);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_device_seed(seed));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kSeed, seed, sizeof seed);
}

/* ---- What is left in RAM */

/* Overwrites the stack the snapshot reads, where the provisioning above left
 * its own copies of the rows. */
static __attribute__((noinline)) void forget_the_provisioning(void)
{
    uint8_t           below[16384u];
    volatile uint8_t *v = below;
    size_t            i;

    for (i = 0u; i < sizeof below; i++) {
        v[i] = 0u;
    }
}

/* The three calls in tfw_boot_hand_over's order, the stack read after each. */
static void test_no_uds_byte_is_left_in_ram_at_hand_over(void)
{
    uint8_t  m[TFW_BOOT_MEASURE_LEN], cdi[TFW_BOOT_MEASURE_LEN], seed[TFW_BOOT_SEED_LEN];
    uint32_t raw[ROWS], complement[ROWS];

    measurement(m);
    TEST_ASSERT_TRUE(provision());
    raw_rows(raw, 0u);
    raw_rows(complement, 0x00FFFFFFu);

    forget_the_provisioning();
    (void)tfw_boot_cdi_init();
    tfw_residue_snapshot();
    TEST_ASSERT_FALSE_MESSAGE(tfw_residue_on_stack(kUds, sizeof kUds), "UDS, init");
    TEST_ASSERT_FALSE_MESSAGE(tfw_residue_on_stack(raw, sizeof raw), "raw rows, init");
    TEST_ASSERT_FALSE_MESSAGE(tfw_residue_on_stack(complement, sizeof complement), "complements, init");
    TEST_ASSERT_EQUAL_UINT(1u, tfw_residue_zero_calls());
    TEST_ASSERT_TRUE_MESSAGE(tfw_residue_last_cleared(0u, 4u * TFW_RP_OTP_PAGE_ROWS, raw, sizeof raw),
                             "the page's raw rows");

    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_derive(m, cdi));
    tfw_residue_snapshot();
    TEST_ASSERT_FALSE_MESSAGE(tfw_residue_on_stack(kUds, sizeof kUds), "UDS, derive");

    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_device_seed(seed));
    tfw_residue_snapshot();
    TEST_ASSERT_FALSE_MESSAGE(tfw_residue_on_stack(kUds, sizeof kUds), "UDS, seed");

    /* The copy init kept is the last thing cleared, and it is gone: nothing
     * more is derived from it. */
    TEST_ASSERT_TRUE_MESSAGE(tfw_residue_last_cleared(0u, sizeof kUds, kUds, sizeof kUds),
                             "the UDS copy, last");
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_boot_cdi_derive(m, cdi));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kZero, cdi, sizeof cdi);
}

/* A refused page can still hold most of a UDS. */
static void test_a_refused_page_leaves_no_row_of_it_in_ram(void)
{
    uint32_t raw[ROWS];

    TEST_ASSERT_TRUE(provision());
    write_raw(PAGE_FIRST + ROWS, 1u);
    raw_rows(raw, 0u);

    forget_the_provisioning();
    (void)tfw_boot_cdi_init();
    tfw_residue_snapshot();
    TEST_ASSERT_FALSE(tfw_residue_on_stack(raw, sizeof raw));
    TEST_ASSERT_FALSE(tfw_residue_on_stack(kUds, sizeof kUds));
    TEST_ASSERT_TRUE(tfw_residue_last_cleared(0u, 4u * TFW_RP_OTP_PAGE_ROWS, raw, sizeof raw));
}

/* ---- What the tier says of itself */

static void test_the_tier_is_trustzone(void)
{
    TEST_ASSERT_EQUAL_UINT8(4u, tfw_boot_cdi_tier());
}

static void test_the_tier_keeps_no_rollback_floor(void)
{
    uint32_t value = 7u;

    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_boot_floor_read(&value));
    TEST_ASSERT_EQUAL_UINT32(7u, value);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_boot_floor_write(8u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_device_seed_from_the_otp_page_is_the_pinned_one);
    RUN_TEST(test_the_cdi_is_the_hmac_of_the_uds_over_the_measurement);
    RUN_TEST(test_after_init_neither_state_reads_the_page);
    RUN_TEST(test_the_page_is_closed_when_the_read_failed);
    RUN_TEST(test_a_blank_page_boots_unprovisioned);
    RUN_TEST(test_a_torn_page_is_not_a_uds);
    RUN_TEST(test_a_wrong_complement_is_not_a_uds);
    RUN_TEST(test_a_row_that_is_not_ecc_is_not_a_uds);
    RUN_TEST(test_a_page_with_another_row_written_is_not_a_uds);
    RUN_TEST(test_a_uds_row_written_inverted_is_read);
    RUN_TEST(test_no_uds_byte_is_left_in_ram_at_hand_over);
    RUN_TEST(test_a_refused_page_leaves_no_row_of_it_in_ram);
    RUN_TEST(test_the_tier_is_trustzone);
    RUN_TEST(test_the_tier_keeps_no_rollback_floor);
    return UNITY_END();
}
