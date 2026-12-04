/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5 HAL's busy-wait bound (tfw_h5_spins_us in
 * src/hal/cortex-m/stm32h5/h5_calc.h), checked on x86: the ADC bounds its
 * calibration, ADRDY and EOC polls with it at 10 ms of core cycles.
 *
 * The expected values are literals worked by hand, never from the code under
 * test: the clock in Hz times the microseconds over 10^6, rounded up, done in
 * 64 bits and saturated at 0xFFFFFFFF. Rounding up keeps the wait never
 * shorter than asked; the 64-bit product keeps 64 MHz * 10000 us from wrapping.
 *
 * The same header's ADC sample-time field (tfw_h5_adc_smpr) and PWM CCER off
 * branch (tfw_h5_pwm_ccer) are pinned here too, from the RM0481 bit layouts.
 * So is where the PWM prescaler's (tfw_h5_pwm_psc) rounding to the nearest
 * divider turns: a divider of n + 0.5 is a clock of 255000 * (n + 0.5) Hz.
 */

#include <stdint.h>

#include "unity.h"
#include "../../src/hal/cortex-m/stm32h5/h5_calc.h"

void setUp(void) {}
void tearDown(void) {}

static void test_the_adc_poll_bound_is_10_ms_of_core_cycles(void)
{
    /* 64 MHz * 10000 us = 640000 spins. */
    TEST_ASSERT_EQUAL_UINT32(640000u, tfw_h5_spins_us(64000000u, TFW_H5_ADC_POLL_US));
    /* 64 MHz * 20 us = 1280 spins: the regulator start-up wait. */
    TEST_ASSERT_EQUAL_UINT32(1280u, tfw_h5_spins_us(64000000u, TFW_H5_ADC_REGUL_US));
}

static void test_spins_do_not_overflow_at_the_widest_products(void)
{
    /* The H5's 250 MHz top clock: 250 * 10000 = 2500000 spins. */
    TEST_ASSERT_EQUAL_UINT32(2500000u, tfw_h5_spins_us(250000000u, TFW_H5_ADC_POLL_US));
    /* 1 MHz * 0xFFFFFFFF us: the widest wait at one spin a microsecond. */
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, tfw_h5_spins_us(1000000u, 0xFFFFFFFFu));
    /* The widest clock, 4294.967295 MHz, for one microsecond: rounds up to 4295. */
    TEST_ASSERT_EQUAL_UINT32(4295u, tfw_h5_spins_us(0xFFFFFFFFu, 1u));
}

static void test_a_part_megahertz_rounds_the_wait_up(void)
{
    /* 64.999999 MHz * 10000 us = 649999.99 spins: the part MHz is carried and
     * the result rounds up to 650000, so the wait is never shorter than asked. */
    TEST_ASSERT_EQUAL_UINT32(650000u, tfw_h5_spins_us(64999999u, TFW_H5_ADC_POLL_US));
    /* 250.999999 MHz * 20 us = 5019.99998 spins: rounds up to 5020. */
    TEST_ASSERT_EQUAL_UINT32(5020u, tfw_h5_spins_us(250999999u, TFW_H5_ADC_REGUL_US));
}

static void test_one_megahertz_gives_one_spin_per_us_and_zero_us_none(void)
{
    /* 1 MHz * 10000 us = 10000 spins: one spin a microsecond. */
    TEST_ASSERT_EQUAL_UINT32(10000u, tfw_h5_spins_us(1000000u, TFW_H5_ADC_POLL_US));
    /* A zero-microsecond wait is no spins, whatever the clock. */
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_spins_us(64000000u, 0u));
}

static void test_an_adc_sample_time_keeps_three_bits_and_channel_19_tops_smpr2(void)
{
    /* Channel 19 is SMPR2's tenth field: 19 % 10 = 9, shift 27, bits 29:27. */
    TEST_ASSERT_EQUAL_HEX32(0x38000000u, tfw_h5_adc_smpr(0u, 19u, 7u));
    /* Writing 0 there clears bits 29:27 and keeps every other bit. */
    TEST_ASSERT_EQUAL_HEX32(0xC7FFFFFFu, tfw_h5_adc_smpr(0xFFFFFFFFu, 19u, 0u));
    /* 0xF is masked to 7: bit 3 does not spill into channel 1's field. */
    TEST_ASSERT_EQUAL_HEX32(0x00000007u, tfw_h5_adc_smpr(0u, 0u, 0xFu));
    /* 8 is masked to 0: nothing lands in channel 2's field. */
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, tfw_h5_adc_smpr(0u, 1u, 8u));
}

static void test_a_pwm_channel_turned_off_clears_its_enable_and_both_polarities_only(void)
{
    /* Channel 1 off: CC1E (bit 0), CC1P (bit 1) and CC1NP (bit 3) cleared, CC1NE and the rest kept. */
    TEST_ASSERT_EQUAL_HEX32(0xFFF4u, tfw_h5_pwm_ccer(0xFFFFu, 1u, 0u));
    /* Channel 4 off: CC4E, CC4P and CC4NP, bits 12, 13 and 15, cleared. */
    TEST_ASSERT_EQUAL_HEX32(0x4FFFu, tfw_h5_pwm_ccer(0xFFFFu, 4u, 0u));
    /* Channel 2 off: only CC2E goes; channels 1, 3 and 4 stay on. */
    TEST_ASSERT_EQUAL_HEX32(0x1101u, tfw_h5_pwm_ccer(0x1111u, 2u, 0u));
}

static void test_the_pwm_prescaler_rounds_a_half_divider_up(void)
{
    /* 255000 * 1.5 = 382500 Hz: 1.5 rounds up to 2, PSC 1. */
    TEST_ASSERT_EQUAL_UINT16(1u, tfw_h5_pwm_psc(382500u));
    /* 255000 * 2.5 = 637500 Hz: 2.5 rounds up to 3, PSC 2. */
    TEST_ASSERT_EQUAL_UINT16(2u, tfw_h5_pwm_psc(637500u));
    /* 255000 * 250.5 = 63877500 Hz: 250.5 rounds up to 251, PSC 250. */
    TEST_ASSERT_EQUAL_UINT16(250u, tfw_h5_pwm_psc(63877500u));
}

static void test_the_pwm_prescaler_rounds_under_a_half_divider_down(void)
{
    /* One clock under 1.5: rounds down to 1, PSC 0. */
    TEST_ASSERT_EQUAL_UINT16(0u, tfw_h5_pwm_psc(382499u));
    /* One clock under 2.5: rounds down to 2, PSC 1. */
    TEST_ASSERT_EQUAL_UINT16(1u, tfw_h5_pwm_psc(637499u));
    /* One clock under 250.5: rounds down to 250, PSC 249. */
    TEST_ASSERT_EQUAL_UINT16(249u, tfw_h5_pwm_psc(63877499u));
}

static void test_a_pwm_channel_turned_on_keeps_every_other_ccer_bit(void)
{
    /* Channel 1 on: CC1P and CC1NP cleared, CC1E set, CC1NE and channels 2-4 kept. */
    TEST_ASSERT_EQUAL_HEX32(0xFFF5u, tfw_h5_pwm_ccer(0xFFFFu, 1u, 1u));
    /* Channel 3 on: bits 11:8 go from 0xF to 0x5, every other bit kept. */
    TEST_ASSERT_EQUAL_HEX32(0xF5FFu, tfw_h5_pwm_ccer(0xFFFFu, 3u, 1u));
    /* Channel 4 on (bit 12): channels 1 and 2, already on, stay on. */
    TEST_ASSERT_EQUAL_HEX32(0x1011u, tfw_h5_pwm_ccer(0x0011u, 4u, 1u));
}

static void test_a_pwm_channel_past_4_wraps_inside_ccer(void)
{
    /* Channel 5 is channel 1's nibble: CC1E, bit 0. */
    TEST_ASSERT_EQUAL_HEX32(0x0001u, tfw_h5_pwm_ccer(0u, 5u, 1u));
    /* Channel 5 off clears bits 3, 1 and 0. */
    TEST_ASSERT_EQUAL_HEX32(0xFFF4u, tfw_h5_pwm_ccer(0xFFFFu, 5u, 0u));
    /* Channel 8 is channel 4's nibble: CC4E, bit 12. */
    TEST_ASSERT_EQUAL_HEX32(0x1000u, tfw_h5_pwm_ccer(0u, 8u, 1u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_adc_poll_bound_is_10_ms_of_core_cycles);
    RUN_TEST(test_spins_do_not_overflow_at_the_widest_products);
    RUN_TEST(test_a_part_megahertz_rounds_the_wait_up);
    RUN_TEST(test_one_megahertz_gives_one_spin_per_us_and_zero_us_none);
    RUN_TEST(test_an_adc_sample_time_keeps_three_bits_and_channel_19_tops_smpr2);
    RUN_TEST(test_a_pwm_channel_turned_off_clears_its_enable_and_both_polarities_only);
    RUN_TEST(test_the_pwm_prescaler_rounds_a_half_divider_up);
    RUN_TEST(test_the_pwm_prescaler_rounds_under_a_half_divider_down);
    RUN_TEST(test_a_pwm_channel_turned_on_keeps_every_other_ccer_bit);
    RUN_TEST(test_a_pwm_channel_past_4_wraps_inside_ccer);
    return UNITY_END();
}
