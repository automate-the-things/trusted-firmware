/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The constants and arithmetic every OTP path of the RP2350 shares
 * (boot/hal/cortex-m/rp2350/rp_otp_calc.h) and the OTP block's registers
 * (src/hal/cortex-m/rp2350/soc_regs.h), against literals from [RP-DS]
 * release 8 and read back through the model of the block
 * (test/model/cortex-m/rp2350/otp_model.h). The second half holds the model
 * itself to the sections it cites, since the later suites rest on it.
 *
 * Nothing here reaches a part: every register is the model's.
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "soc_regs.h"
#include "rp_flash.h"
#include "rp_otp_calc.h"
#include "otp_model.h"

#define PAGE 60u /* rows 0xf00 to 0xf3f */

typedef int (*otp_access_fn)(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags);

static uint32_t last_addr;

volatile uint32_t *tfw_cm_model_reg(uint32_t addr)
{
    volatile uint32_t *reg = rp_otp_reg(addr);

    TEST_ASSERT_NOT_NULL_MESSAGE(reg, "a register the OTP model does not hold");
    last_addr = addr;
    return reg;
}

void setUp(void)
{
    rp_otp_blank();
    last_addr = 0u;
}

void tearDown(void) {}

static int otp_access(void *buf, uint32_t len, uint32_t row_and_flags)
{
    otp_access_fn fn = (otp_access_fn)tfw_rp_rom_func(TFW_RP_ROM_OTP_ACCESS);

    TEST_ASSERT_NOT_NULL(fn);
    return fn((uint8_t *)buf, len, row_and_flags);
}

static int write_raw(uint32_t row, uint32_t value)
{
    return otp_access(&value, sizeof value, row | TFW_RP_OTP_IS_WRITE);
}

static int write_ecc(uint32_t row, uint16_t value)
{
    return otp_access(&value, sizeof value, row | TFW_RP_OTP_IS_WRITE | TFW_RP_OTP_IS_ECC);
}

/* The faults one guarded read raises. */
static uint32_t faults_raw(uint32_t row)
{
    uint32_t before = rp_otp_faults();

    (void)TFW_RP_OTP_RAW_GUARDED(row);
    return rp_otp_faults() - before;
}

static uint32_t faults_ecc(uint32_t row)
{
    uint32_t before = rp_otp_faults();

    (void)TFW_RP_OTP_ECC_GUARDED(row);
    return rp_otp_faults() - before;
}

/* ---- The layout */

static void test_page_60_is_rows_0xf00_to_0xf3f(void)
{
    TEST_ASSERT_EQUAL_HEX32(0xF00u, tfw_rp_otp_page_row(PAGE));
    TEST_ASSERT_EQUAL_HEX32(0xF3Fu, tfw_rp_otp_page_row(PAGE) + TFW_RP_OTP_PAGE_ROWS - 1u);

    /* The model closes the same rows when page 60's lock is on, and no other. */
    TFW_RP_OTP_SW_LOCK(PAGE) = TFW_RP_OTP_SW_LOCK_CLOSED;
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xEFFu));
    TEST_ASSERT_EQUAL_UINT32(1u, faults_raw(tfw_rp_otp_page_row(PAGE)));
    TEST_ASSERT_EQUAL_UINT32(1u, faults_raw(0xF3Fu));
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xF40u));
}

static void test_the_uds_rows_and_their_complement_rows(void)
{
    uint32_t i;

    TEST_ASSERT_EQUAL_UINT32(16u, TFW_RP_OTP_UDS_ROWS);
    TEST_ASSERT_EQUAL_HEX32(0xF00u, tfw_rp_otp_uds_row(PAGE, 0u));
    TEST_ASSERT_EQUAL_HEX32(0xF0Fu, tfw_rp_otp_uds_row(PAGE, 15u));
    TEST_ASSERT_EQUAL_HEX32(0xF20u, tfw_rp_otp_complement_row(PAGE, 0u));
    TEST_ASSERT_EQUAL_HEX32(0xF2Fu, tfw_rp_otp_complement_row(PAGE, 15u));

    /* The complement is of the whole raw row, ECC bits included (§13.8.2). */
    for (i = 0u; i < TFW_RP_OTP_UDS_ROWS; i++) {
        uint32_t raw;

        TEST_ASSERT_EQUAL_INT(0, write_ecc(tfw_rp_otp_uds_row(PAGE, i), (uint16_t)(0x0101u * i + 1u)));
        raw = TFW_RP_OTP_RAW_GUARDED(tfw_rp_otp_uds_row(PAGE, i));
        TEST_ASSERT_EQUAL_INT(0, write_raw(tfw_rp_otp_complement_row(PAGE, i), tfw_rp_otp_complement(raw)));
        TEST_ASSERT_EQUAL_HEX32(0x00FFFFFFu, raw ^ TFW_RP_OTP_RAW_GUARDED(0xF20u + i));
    }
    /* A 32-bit ECC read is two neighbouring rows, the lower in the low half. */
    TEST_ASSERT_EQUAL_HEX32(0x01020001u, TFW_RP_OTP_ECC_GUARDED(0xF00u));
    TEST_ASSERT_EQUAL_UINT32(0u, rp_otp_faults());
}

static void test_the_free_pages_are_3_to_60(void)
{
    TEST_ASSERT_FALSE(TFW_RP_OTP_PAGE_IS_FREE(2u));
    TEST_ASSERT_TRUE(TFW_RP_OTP_PAGE_IS_FREE(3u));
    TEST_ASSERT_TRUE(TFW_RP_OTP_PAGE_IS_FREE(60u));
    TEST_ASSERT_FALSE(TFW_RP_OTP_PAGE_IS_FREE(61u));
}

/* Every data value's row is the one the model writes, whose own code is
 * separate, and no row with one or two bits wrong passes for ECC. */
static void test_an_ecc_row_is_told_from_one_with_a_wrong_bit(void)
{
    uint32_t bit, value;

    TEST_ASSERT_EQUAL_HEX32(0x230001u, tfw_rp_otp_ecc(0x0001u));
    TEST_ASSERT_TRUE(tfw_rp_otp_is_ecc(0x000000u));
    TEST_ASSERT_TRUE(tfw_rp_otp_is_ecc(0x230001u));
    TEST_ASSERT_TRUE(tfw_rp_otp_is_ecc(0xDCFFFEu)); /* written inverted */
    for (bit = 0u; bit < 24u; bit++) {
        TEST_ASSERT_FALSE(tfw_rp_otp_is_ecc(0x230001u ^ (1u << bit)));
        TEST_ASSERT_FALSE(tfw_rp_otp_is_ecc(0xDCFFFEu ^ (1u << bit)));
        TEST_ASSERT_FALSE(tfw_rp_otp_is_ecc(0x230001u ^ (1u << bit) ^ (1u << ((bit + 1u) % 22u))));
    }
    for (value = 0u; value <= 0xFFFFu; value += 0x0101u) {
        rp_otp_blank();
        TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF00u, (uint16_t)value));
        TEST_ASSERT_EQUAL_HEX32(rp_otp_row(0xF00u), tfw_rp_otp_ecc((uint16_t)value));
    }
}

/* ---- The locks */

static void test_sw_lock60_is_at_0x401200f0_and_0xf_closes_both_states(void)
{
    TFW_RP_OTP_SW_LOCK(PAGE) = TFW_RP_OTP_SW_LOCK_CLOSED;
    TEST_ASSERT_EQUAL_HEX32(0x401200F0u, last_addr);
    TEST_ASSERT_EQUAL_HEX32(0xFu, TFW_RP_OTP_SW_LOCK_CLOSED);
    TEST_ASSERT_EQUAL_HEX32(0xFu, TFW_RP_OTP_SW_LOCK(PAGE));
}

static void test_the_lock_word_only_sets_bits_from_stage_to_stage(void)
{
    const uint32_t row = tfw_rp_otp_lock1_row(PAGE);
    const uint32_t stage[3] = {
        0u,
        tfw_rp_otp_lock_row_value(TFW_RP_OTP_LOCK_NS_BL_CLOSED),
        tfw_rp_otp_lock_row_value(TFW_RP_OTP_LOCK_FINAL),
    };
    uint32_t i;

    TEST_ASSERT_EQUAL_HEX32(0xFF8u, tfw_rp_otp_lock0_row(PAGE));
    TEST_ASSERT_EQUAL_HEX32(0xFF9u, row);
    TEST_ASSERT_EQUAL_HEX32(0x3C3C3Cu, stage[1]);
    TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, stage[2]);

    for (i = 1u; i < 3u; i++) {
        TEST_ASSERT_EQUAL_HEX32(stage[i - 1u], stage[i - 1u] & stage[i]);
        TEST_ASSERT_NOT_EQUAL(stage[i - 1u], stage[i]);
        TEST_ASSERT_EQUAL_INT(0, write_raw(row, stage[i]));
        rp_otp_reset();
        TEST_ASSERT_EQUAL_HEX32(stage[i] & 0xFu, TFW_RP_OTP_SW_LOCK(PAGE));
    }
    /* Closed to Non-secure code, read-only to Secure code. */
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xF00u));
    TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED, write_raw(0xF00u, 1u));
    rp_otp_run_as(RP_OTP_NONSECURE);
    TEST_ASSERT_EQUAL_UINT32(1u, faults_raw(0xF00u));
}

static void test_a_soft_lock_is_or_ed_and_lasts_until_reset(void)
{
    TFW_RP_OTP_SW_LOCK(PAGE) = 0x4u;
    TFW_RP_OTP_SW_LOCK(PAGE) = 0x1u;
    TEST_ASSERT_EQUAL_HEX32(0x5u, TFW_RP_OTP_SW_LOCK(PAGE));
    TFW_RP_OTP_SW_LOCK(PAGE) = 0x0u;
    TEST_ASSERT_EQUAL_HEX32(0x5u, TFW_RP_OTP_SW_LOCK(PAGE));

    /* SEC is read-only to Non-secure code, which still advances its own. */
    rp_otp_run_as(RP_OTP_NONSECURE);
    TFW_RP_OTP_SW_LOCK(PAGE) = TFW_RP_OTP_SW_LOCK_CLOSED;
    TEST_ASSERT_EQUAL_HEX32(0xDu, TFW_RP_OTP_SW_LOCK(PAGE));

    rp_otp_reset();
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_RP_OTP_SW_LOCK(PAGE));
    TEST_ASSERT_EQUAL_HEX32(0u, rp_otp_row(tfw_rp_otp_lock1_row(PAGE)));
}

static void test_a_closed_page_faults_in_both_states(void)
{
    static const rp_otp_state_t state[2] = { RP_OTP_SECURE, RP_OTP_NONSECURE };
    uint32_t i;

    TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF00u, 0x1234u));
    TFW_RP_OTP_SW_LOCK(PAGE) = TFW_RP_OTP_SW_LOCK_CLOSED;

    for (i = 0u; i < 2u; i++) {
        uint32_t before, word;

        rp_otp_run_as(state[i]);
        TEST_ASSERT_EQUAL_UINT32(1u, faults_ecc(0xF00u));
        TEST_ASSERT_EQUAL_UINT32(1u, faults_raw(0xF00u));
        /* Unguarded, the answer is all ones and no fault (§13.1.1). */
        before = rp_otp_faults();
        TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, TFW_CM_REG(0x40130000u + 2u * 0xF00u));
        TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, TFW_CM_REG(0x40134000u + 4u * 0xF00u));
        TEST_ASSERT_EQUAL_UINT32(before, rp_otp_faults());
        TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED, otp_access(&word, sizeof word, 0xF00u));
        TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED, write_raw(0xF10u, 1u));
    }
    TEST_ASSERT_EQUAL_HEX32(0u, rp_otp_row(0xF10u));
}

static void test_a_write_that_clears_a_bit_is_refused(void)
{
    uint32_t rows[3] = { 0x000003u, 0x000004u, 0x000008u };

    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF11u, 0x000006u));
    /* The write stops at the row it cannot make: the one before it is in. */
    TEST_ASSERT_EQUAL_INT(RP_OTP_UNSUPPORTED_MODIFICATION,
                          otp_access(rows, sizeof rows, 0xF10u | TFW_RP_OTP_IS_WRITE));
    TEST_ASSERT_EQUAL_HEX32(0x000003u, rp_otp_row(0xF10u));
    TEST_ASSERT_EQUAL_HEX32(0x000006u, rp_otp_row(0xF11u));
    TEST_ASSERT_EQUAL_HEX32(0x000000u, rp_otp_row(0xF12u));

    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF11u, 0x000007u));
    TEST_ASSERT_EQUAL_HEX32(0x000007u, rp_otp_row(0xF11u));
}

static void test_a_blank_part_opens_pages_2_to_61(void)
{
    uint32_t page;

    for (page = 2u; page <= 61u; page++) {
        uint32_t row = tfw_rp_otp_page_row(page);

        rp_otp_run_as(RP_OTP_NONSECURE);
        TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(row));
        rp_otp_run_as(RP_OTP_SECURE);
        TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(row));
        TEST_ASSERT_EQUAL_INT(0, write_raw(row, 1u));
    }
    /* The factory's own locks: page 0 is read-only to all, and Non-secure
     * code writes none of 1, 2, 62 and 63. */
    TEST_ASSERT_EQUAL_HEX32(0x5u, TFW_RP_OTP_SW_LOCK(0u));
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_RP_OTP_SW_LOCK(1u));
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_RP_OTP_SW_LOCK(2u));
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_RP_OTP_SW_LOCK(3u));
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_RP_OTP_SW_LOCK(61u));
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_RP_OTP_SW_LOCK(62u));
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_RP_OTP_SW_LOCK(63u));
    TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED, write_raw(0x000u, 1u));
}

/* ---- The model's own rules, which the provisioning and the read rest on */

/* 0x0001 by §13.6.2's table: parity bits 0, 1 and 5. */
static void test_the_ecc_corrects_one_bit_and_a_guarded_read_faults_on_two(void)
{
    uint32_t bit;

    TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF00u, 0x0001u));
    TEST_ASSERT_EQUAL_HEX32(0x230001u, rp_otp_row(0xF00u));

    for (bit = 0u; bit < 22u; bit++) {
        rp_otp_disturb(0xF00u, 1u << bit);
        TEST_ASSERT_EQUAL_HEX32(0x00000001u, TFW_RP_OTP_ECC_GUARDED(0xF00u));
        TEST_ASSERT_EQUAL_UINT32(0u, rp_otp_faults());
        rp_otp_disturb(0xF00u, (1u << bit) | (1u << ((bit + 1u) % 22u)));
        TEST_ASSERT_EQUAL_UINT32(1u, faults_ecc(0xF00u));
        rp_otp_blank();
        TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF00u, 0x0001u));
    }
}

/* E17: the guarded read checks the row beside the one asked for as well. */
static void test_a_guarded_ecc_read_faults_on_the_row_beside_it(void)
{
    TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF00u, 0x0001u));
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF01u, 0x000003u));
    TEST_ASSERT_EQUAL_UINT32(1u, faults_ecc(0xF00u));
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xF00u));
}

/* A row the ECC cannot correct never comes back as data with an OK. */
static void test_otp_access_does_not_answer_ok_for_a_row_past_correction(void)
{
    uint16_t back[3] = { 0u, 0u, 0u };

    TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF00u, 0x0001u));
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF01u, 0x000003u));
    TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF02u, 0x0002u));
    TEST_ASSERT_NOT_EQUAL(0, otp_access(back, sizeof back, 0xF00u | TFW_RP_OTP_IS_ECC));
    TEST_ASSERT_EQUAL_UINT32(1u, rp_otp_faults());
    TEST_ASSERT_EQUAL_HEX16(0x0001u, back[0]);
    TEST_ASSERT_EQUAL_HEX16(0xFFFFu, back[1]);
    TEST_ASSERT_EQUAL_HEX16(0x0000u, back[2]);
}

static void test_a_row_with_one_set_bit_is_written_inverted(void)
{
    uint16_t back = 0u;

    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF00u, 0x000002u));
    TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF00u, 0x0001u));
    TEST_ASSERT_EQUAL_HEX32(0xDCFFFEu, rp_otp_row(0xF00u));
    TEST_ASSERT_EQUAL_INT(0, otp_access(&back, sizeof back, 0xF00u | TFW_RP_OTP_IS_ECC));
    TEST_ASSERT_EQUAL_HEX16(0x0001u, back);

    /* The set bit is one the row wants: nothing is inverted. */
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF02u, 0x000001u));
    TEST_ASSERT_EQUAL_INT(0, write_ecc(0xF02u, 0x0001u));
    TEST_ASSERT_EQUAL_HEX32(0x230001u, rp_otp_row(0xF02u));
}

/* Nothing is written for a buffer off its row's alignment, a part of a row or
 * a row past the array. */
static void test_otp_access_refuses_a_buffer_that_is_not_whole_rows(void)
{
    uint32_t rows[2] = { 0x000001u, 0x000001u };

    TEST_ASSERT_EQUAL_INT(RP_OTP_BAD_ALIGNMENT,
                          otp_access((uint8_t *)rows + 1, 4u, 0xF10u | TFW_RP_OTP_IS_WRITE));
    TEST_ASSERT_EQUAL_INT(RP_OTP_INVALID_ARG,
                          otp_access(rows, 6u, 0xF10u | TFW_RP_OTP_IS_WRITE));
    TEST_ASSERT_EQUAL_INT(RP_OTP_INVALID_ARG,
                          otp_access(rows, sizeof rows, 0xFFFu | TFW_RP_OTP_IS_WRITE));
    TEST_ASSERT_EQUAL_HEX32(0u, rp_otp_row(0xF10u));
    TEST_ASSERT_EQUAL_HEX32(0x141414u, rp_otp_row(0xFFFu));
}

static void test_a_power_cut_stops_after_the_nth_bit(void)
{
    rp_otp_cut_after(2u);
    (void)write_raw(0xF10u, 0x000007u);
    TEST_ASSERT_FALSE(rp_otp_powered());
    TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED, write_raw(0xF11u, 0x000001u));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, TFW_RP_OTP_RAW_GUARDED(0xF10u));
    TEST_ASSERT_EQUAL_HEX32(0x000003u, rp_otp_row(0xF10u));
    TEST_ASSERT_EQUAL_HEX32(0x000000u, rp_otp_row(0xF11u));

    rp_otp_reset();
    TEST_ASSERT_TRUE(rp_otp_powered());
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF10u, 0x000007u));
    TEST_ASSERT_EQUAL_HEX32(0x000007u, rp_otp_row(0xF10u));
}

/* §13.5.4: a lock word answers to its own page's lock and is always readable.
 * E15: the ROM holds a write to page 62's or 63's lock as well. E28: a key on
 * page 62 reaches words 0 to 31. */
static void test_a_lock_word_has_its_own_lock_and_the_errata_s(void)
{
    TFW_RP_OTP_SW_LOCK(PAGE) = TFW_RP_OTP_SW_LOCK_CLOSED;
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xFF9u));
    TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED, write_raw(0xFF9u, 0x3C3C3Cu));
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xFF7u, 0x3C3C3Cu));

    TFW_RP_OTP_SW_LOCK(63u) = 0x1u;
    TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED, write_raw(0xFF5u, 0x3C3C3Cu));
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xF87u, 0x040404u));
    TFW_RP_OTP_SW_LOCK(63u) = 0x3u;
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xFF5u));

    /* PAGE60_LOCK0 and PAGE62_LOCK0: write key 1, inaccessible without it. */
    rp_otp_reset();
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xFF8u, 0x414141u));
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xFFCu, 0x414141u));
    rp_otp_reset();
    TEST_ASSERT_EQUAL_UINT32(1u, faults_raw(0xF00u));
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xEC0u));
    TEST_ASSERT_EQUAL_UINT32(1u, faults_raw(0xF80u));
    TEST_ASSERT_EQUAL_UINT32(1u, faults_raw(0xFBFu));
    TEST_ASSERT_EQUAL_UINT32(0u, faults_raw(0xFC0u));
}

/* One copy of three does not lock a page (§13.5.1), and a read alias takes no
 * write (§13.1). */
static void test_one_copy_of_a_lock_is_out_voted_and_a_read_alias_takes_no_write(void)
{
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xFF9u, 0x00000Fu));
    rp_otp_reset();
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_RP_OTP_SW_LOCK(PAGE));
    TEST_ASSERT_EQUAL_INT(0, write_raw(0xFF9u, 0x000F0Fu));
    rp_otp_reset();
    TEST_ASSERT_EQUAL_HEX32(0xFu, TFW_RP_OTP_SW_LOCK(PAGE));

    TFW_RP_OTP_RAW_GUARDED(0xEC0u) = 1u;
    TEST_ASSERT_EQUAL_UINT32(1u, rp_otp_faults());
    TEST_ASSERT_EQUAL_HEX32(0u, rp_otp_row(0xEC0u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_page_60_is_rows_0xf00_to_0xf3f);
    RUN_TEST(test_the_uds_rows_and_their_complement_rows);
    RUN_TEST(test_the_free_pages_are_3_to_60);
    RUN_TEST(test_an_ecc_row_is_told_from_one_with_a_wrong_bit);
    RUN_TEST(test_sw_lock60_is_at_0x401200f0_and_0xf_closes_both_states);
    RUN_TEST(test_the_lock_word_only_sets_bits_from_stage_to_stage);
    RUN_TEST(test_a_soft_lock_is_or_ed_and_lasts_until_reset);
    RUN_TEST(test_a_closed_page_faults_in_both_states);
    RUN_TEST(test_a_write_that_clears_a_bit_is_refused);
    RUN_TEST(test_a_blank_part_opens_pages_2_to_61);
    RUN_TEST(test_the_ecc_corrects_one_bit_and_a_guarded_read_faults_on_two);
    RUN_TEST(test_a_guarded_ecc_read_faults_on_the_row_beside_it);
    RUN_TEST(test_otp_access_does_not_answer_ok_for_a_row_past_correction);
    RUN_TEST(test_a_row_with_one_set_bit_is_written_inverted);
    RUN_TEST(test_otp_access_refuses_a_buffer_that_is_not_whole_rows);
    RUN_TEST(test_a_power_cut_stops_after_the_nth_bit);
    RUN_TEST(test_a_lock_word_has_its_own_lock_and_the_errata_s);
    RUN_TEST(test_one_copy_of_a_lock_is_out_voted_and_a_read_alias_takes_no_write);
    return UNITY_END();
}
