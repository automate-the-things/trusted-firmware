/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The i.MX 95 port's arithmetic, checked on x86 against the file the M7
 * image links (src/hal/cortex-m/imx95/soc_calc.c).
 *
 * The divisors are literals worked by hand from the LPUART's formula,
 * baud = clk / (OSR+1) / SBR, at the 24 MHz root the board profile names:
 * 115200 is 208.33 clocks a bit, which 4x52, 8x26, 13x16, 16x13 and 26x8
 * come equally near, so the highest ratio, 26, wins; 9600 is 2500 exactly,
 * 25x100 the highest of the exact ones. A computed vector would move with the
 * code it pins.
 */

#include "unity.h"
#include "soc_calc.h"

void setUp(void) {}
void tearDown(void) {}

#define CLK 24000000u

static void test_9600_is_exact(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 9600u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x18000064u, reg);    /* OSR 24 (x25), SBR 100 */
}

static void test_a_ratio_below_8_sets_bothedge(void)
{
    uint32_t reg = 0u;

    /* 4 Mbaud is 6 clocks a bit: x6, SBR 1, the only exact divisor. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 4000000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x05020001u, reg);
}

static void test_a_zero_baud_or_clock_is_out_of_range(void)
{
    uint32_t reg = 0xA5A5A5A5u;

    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(CLK, 0u, &reg));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(0u, 115200u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);    /* untouched on a refusal */
}

static void test_a_baud_past_the_clock_is_out_of_range(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(CLK, 12000000u, &reg));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(CLK, 0xFFFFFFFFu, &reg));
}

static void test_a_divisor_more_than_3_percent_off_is_refused(void)
{
    uint32_t reg = 0u;

    /* 5 Mbaud is 4.8 clocks a bit: x5 gives 4.8 Mbaud, 4 % slow, the nearest. */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(CLK, 5000000u, &reg));
}

/* The 3 % limit is inclusive, 1000 baud asked:
 *   4850 Hz: x5, SBR 1 gives 970 baud, 30 off (3.0 % slow), the nearest: accepted.
 *   4849 Hz: x5, SBR 1 gives 969 baud, 31 off (3.1 % slow), the nearest: refused. */
static void test_an_error_of_exactly_3_percent_is_accepted_and_one_baud_more_is_not(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(4850u, 1000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x04020001u, reg);  /* x5, BOTHEDGE, SBR 1 */

    reg = 0xA5A5A5A5u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(4849u, 1000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);
}

static void test_a_baud_below_the_divisor_is_out_of_range(void)
{
    uint32_t reg = 0u;

    /* 50 baud wants SBR 15000 at x32, past the field's 8191. */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(CLK, 50u, &reg));
    /* 300 baud is SBR 2500 at x32. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 300u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x1F0009C4u, reg);
}

static void test_a_quotient_just_under_8192_takes_sbr_8191(void)
{
    uint32_t reg = 0u;

    /* 26213600 Hz, 100 baud: x32 is 8191.75 clocks a divisor, which rounds
     * to 8192, past the field. The nearest legal SBR is 8191, 100.009 baud,
     * which truncates to 100: within 3 %, so not a refusal. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(26213600u, 100u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x1F001FFFu, reg);     /* OSR 31 (x32), SBR 8191 */
}

/* A quotient past SBR's 13 bits is held at 8191, not skipped: 90 baud at
 * 24 MHz is 8333.3 clocks a divisor at x32, past 8191; x32 SBR 8191 is
 * 91.56 baud, 1.7 % fast and within 3 %. 89 baud (2.9 % fast) is taken the
 * same way; 88 baud (4.05 % fast) is refused. */
static void test_a_quotient_past_8191_is_held_at_sbr_8191(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_imx95_lpuart_baud(CLK, 90u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x1F001FFFu, reg);  /* OSR 31 (x32), SBR 8191 */

    reg = 0u;
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_imx95_lpuart_baud(CLK, 89u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x1F001FFFu, reg);

    reg = 0xA5A5A5A5u;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(CLK, 88u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);
}

/* A capped divisor is weighed on its real rate, not a truncated one: 44 baud
 * on a 12 MHz root at x32 SBR 8191 is 45.78 baud, 4.05 % fast (truncated 45
 * would look 2.27 %), so it is refused. At 100 baud, 26997536 Hz is
 * 103 x 262112, so x32 SBR 8191 is exactly 103.000 baud, 3.0 % fast, and
 * taken; 26997537 Hz is 103.0000038 baud, just over 3 % (it truncates to
 * 103), and refused. */
static void test_a_capped_divisor_is_weighed_on_its_real_rate(void)
{
    uint32_t reg = 0xA5A5A5A5u;

    TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(12000000u, 44u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);

    reg = 0u;
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_imx95_lpuart_baud(26997536u, 100u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x1F001FFFu, reg);  /* OSR 31 (x32), SBR 8191 */

    reg = 0xA5A5A5A5u;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(26997537u, 100u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);
}

/* A half-way quotient rounds up: 800 baud at 24 MHz is 937.5 clocks a divisor
 * at x32, which rounds to 938 (799.57 baud, truncated 799), so x30, SBR 1000,
 * exactly 800 baud, wins; rounding the half down would take x32, SBR 937. */
static void test_a_half_way_quotient_rounds_up(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 800u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x1D0003E8u, reg);     /* OSR 29 (x30), SBR 1000 */
}

/* BOTHEDGE is for ratios below 8 only, at 24 MHz:
 *   3 Mbaud is 8 clocks a bit: x8, SBR 1 and x4, SBR 2 are both exact, the
 *   higher ratio, 8, wins and samples one edge: OSR 7, BOTHEDGE clear.
 *   3428571 baud is 7.0000006 clocks a bit: x7, SBR 1 gives 3428571, the only
 *   exact divisor, and x7 is below single-edge's minimum: OSR 6, BOTHEDGE set. */
static void test_a_ratio_of_8_clears_bothedge_and_a_ratio_of_7_sets_it(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 3000000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x07000001u, reg);  /* x8, SBR 1 */

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 3428571u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x06020001u, reg);  /* x7, BOTHEDGE, SBR 1 */
}

/* A divisor that runs fast is weighed by its error as a slow one is:
 *   115200 at 24 MHz is 208.33 clocks a bit; the 208-clock divisors give
 *   115384 baud, 184 fast, the nearest, and of them the highest ratio wins:
 *   x26, SBR 8.
 *   1000 baud asked of 5150 Hz: x5, SBR 1 gives 1030, 30 off (3.0 % fast),
 *   the nearest: accepted; of 5155 Hz it gives 1031, 31 off (3.1 % fast):
 *   refused, the register untouched. */
static void test_a_fast_divisor_is_weighed_by_its_error_as_a_slow_one_is(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 115200u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x19000008u, reg);  /* OSR 25 (x26), SBR 8 */

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(5150u, 1000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x04020001u, reg);  /* x5, BOTHEDGE, SBR 1 */

    reg = 0xA5A5A5A5u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(5155u, 1000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);
}

static void test_a_ratio_of_4_is_the_lowest_and_samples_both_edges(void)
{
    uint32_t reg = 0u;

    /* 24 MHz / 6 Mbaud = 4: OSR 3 (x4), both edges, SBR 1 */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(CLK, 6000000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x03020001u, reg);

    /* 8 Mbaud would need x3, which is not tried: x4, SBR 1 gives
     * 6 Mbaud, 25 % slow, so it is refused and reg is untouched */
    reg = 0xA5A5A5A5u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(CLK, 8000000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);
}

static void test_a_baud_whose_3_percent_passes_2_to_the_32_is_weighed_without_wrapping(void)
{
    uint32_t reg = 0u;

    /* 143165577 is the least baud whose 3 % bound, baud * 30, passes
     * 2^32. OSR 14 (x15), SBR 2: 4294967295 / 30 = 143165576, 1 baud
     * slow, the nearest; a wrapped bound would refuse it. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(0xFFFFFFFFu, 143165577u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x0E000002u, reg);
}

/* baud * ratio must fit 32 bits: a ratio whose product passes 2^32 is
 * skipped, never wrapped. 0x3FFFFFFF x4 = 0xFFFFFFFC is the last that fits
 * (x4 only, SBR 1, 0xFFFFFFFF / 4 exactly); 0x40000000 x4 = 2^32 wraps to 0,
 * as every even ratio's product does, so no ratio is left and it is refused. */
static void test_a_baud_whose_product_with_the_ratio_passes_2_to_the_32_is_skipped(void)
{
    uint32_t reg = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_imx95_lpuart_baud(0xFFFFFFFFu, 0x3FFFFFFFu, &reg));
    TEST_ASSERT_EQUAL_HEX32(0x03020001u, reg);

    reg = 0xA5A5A5A5u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_imx95_lpuart_baud(0xFFFFFFFFu, 0x40000000u, &reg));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, reg);    /* untouched on a refusal */
}

static void test_the_gpio_banks(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x47400000u, tfw_imx95_gpio_base(0u));
    TEST_ASSERT_EQUAL_HEX32(0x43810000u, tfw_imx95_gpio_base(1u));
    TEST_ASSERT_EQUAL_HEX32(0x43820000u, tfw_imx95_gpio_base(2u));
    TEST_ASSERT_EQUAL_HEX32(0x43840000u, tfw_imx95_gpio_base(3u));
    TEST_ASSERT_EQUAL_HEX32(0x43850000u, tfw_imx95_gpio_base(4u));
}

static void test_a_bank_past_gpio5_has_no_base(void)
{
    TEST_ASSERT_EQUAL_HEX32(0u, tfw_imx95_gpio_base(5u));
    TEST_ASSERT_EQUAL_HEX32(0u, tfw_imx95_gpio_base(0xFFu));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_9600_is_exact);
    RUN_TEST(test_a_ratio_below_8_sets_bothedge);
    RUN_TEST(test_a_zero_baud_or_clock_is_out_of_range);
    RUN_TEST(test_a_baud_past_the_clock_is_out_of_range);
    RUN_TEST(test_a_divisor_more_than_3_percent_off_is_refused);
    RUN_TEST(test_an_error_of_exactly_3_percent_is_accepted_and_one_baud_more_is_not);
    RUN_TEST(test_a_baud_below_the_divisor_is_out_of_range);
    RUN_TEST(test_a_quotient_just_under_8192_takes_sbr_8191);
    RUN_TEST(test_a_quotient_past_8191_is_held_at_sbr_8191);
    RUN_TEST(test_a_capped_divisor_is_weighed_on_its_real_rate);
    RUN_TEST(test_a_half_way_quotient_rounds_up);
    RUN_TEST(test_a_ratio_of_8_clears_bothedge_and_a_ratio_of_7_sets_it);
    RUN_TEST(test_a_fast_divisor_is_weighed_by_its_error_as_a_slow_one_is);
    RUN_TEST(test_a_ratio_of_4_is_the_lowest_and_samples_both_edges);
    RUN_TEST(test_a_baud_whose_3_percent_passes_2_to_the_32_is_weighed_without_wrapping);
    RUN_TEST(test_a_baud_whose_product_with_the_ratio_passes_2_to_the_32_is_skipped);
    RUN_TEST(test_the_gpio_banks);
    RUN_TEST(test_a_bank_past_gpio5_has_no_base);
    return UNITY_END();
}
