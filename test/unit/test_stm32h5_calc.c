/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5 SoC's arithmetic (src/hal/cortex-m/stm32h5/h5_calc.h), checked
 * on x86: everything its HAL and tfw-boot's UART compute before a register
 * write. The register writes themselves are the part's and need the board.
 *
 * The expected values are literals worked from ST's sources (cited in
 * docs/boards/stm32h573i-dk.md), never from the code under test: the USART's
 * BRR is the kernel clock over the rate with OVER8 0; VOS3 takes 20 MHz a
 * wait state to 100 MHz; the IWDG divides the LSI by 4 << PR into a 12-bit
 * reload; GPIOA is at 0x42020000 and the banks 0x400 apart; MACMDIOAR's CR
 * codes 0 to 5 divide by 42, 62, 16, 26, 102 and 124 (the CMSIS header's
 * ETH_MACMDIOAR_CR_DIVx); ADC_CCR's PRESC codes 0 to 7 divide by 1, 2, 4, 6,
 * 8, 10, 12 and 16 (LL_ADC_CLOCK_ASYNC_DIVx).
 */

#include <stdint.h>

#include "unity.h"
#include "../../src/hal/cortex-m/stm32h5/h5_calc.h"

void setUp(void) {}
void tearDown(void) {}

/* ---------------------------------------------------------------- USART BRR */

static void test_brr_at_the_session_rate_is_556(void)
{
    /* 64 MHz / 115200 = 555.6: rounded to the nearest, 556, 0.08% slow. */
    TEST_ASSERT_EQUAL_UINT32(556u, tfw_h5_usart_brr(64000000u, 115200u));
}

static void test_brr_rounds_to_the_nearest(void)
{
    TEST_ASSERT_EQUAL_UINT32(6667u, tfw_h5_usart_brr(64000000u, 9600u));   /* 6666.7 */
    TEST_ASSERT_EQUAL_UINT32(1111u, tfw_h5_usart_brr(64000000u, 57600u));  /* 1111.1 */
}

static void test_brr_holds_the_usarts_range(void)
{
    TEST_ASSERT_EQUAL_UINT32(16u, tfw_h5_usart_brr(64000000u, 4000000u));
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr(64000000u, 5000000u));   /* 12.8: below 16 */
    TEST_ASSERT_EQUAL_UINT32(64000u, tfw_h5_usart_brr(64000000u, 1000u));
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr(64000000u, 900u));       /* 71111: past 0xFFFF */
}

static void test_brr_refuses_a_zero_rate(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr(64000000u, 0u));
}

static void test_brr_does_not_overflow_at_the_widest_inputs(void)
{
    /* kernel + baud / 2 would wrap in 32 bits. */
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr(0xFFFFFFFFu, 0xFFFFFFFFu));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFu, tfw_h5_usart_brr(0xFFFFFFFFu, 65537u));
}

static void test_brr_rounds_a_half_up_and_checks_its_range_after_rounding(void)
{
    /* 64 MHz / 204800 = 312.5: an exact half rounds up. */
    TEST_ASSERT_EQUAL_UINT32(313u, tfw_h5_usart_brr(64000000u, 204800u));
    /* 15.5 rounds to 16, the floor: taken. */
    TEST_ASSERT_EQUAL_UINT32(16u, tfw_h5_usart_brr(31u, 2u));
    /* 65534.5 rounds to 0xFFFF, the ceiling: taken. */
    TEST_ASSERT_EQUAL_UINT32(0xFFFFu, tfw_h5_usart_brr(131069u, 2u));
    /* 65535.5 rounds to 65536, past the ceiling: refused. */
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr(131071u, 2u));
}

/* ------------------------------------------------------- flash wait states */

static void test_wait_states_step_every_20_mhz(void)
{
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_flash_ws_vos3(20000000u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_flash_ws_vos3(20000001u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_flash_ws_vos3(40000000u));
    TEST_ASSERT_EQUAL_UINT8(2u, tfw_h5_flash_ws_vos3(60000000u));
    TEST_ASSERT_EQUAL_UINT8(3u, tfw_h5_flash_ws_vos3(80000000u));
    TEST_ASSERT_EQUAL_UINT8(4u, tfw_h5_flash_ws_vos3(80000001u));
    TEST_ASSERT_EQUAL_UINT8(4u, tfw_h5_flash_ws_vos3(100000000u));
}

static void test_the_hsi_needs_three_wait_states(void)
{
    TEST_ASSERT_EQUAL_UINT8(3u, tfw_h5_flash_ws_vos3(64000000u));
}

static void test_a_clock_past_vos3_has_no_setting(void)
{
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_h5_flash_ws_vos3(100000001u));
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_h5_flash_ws_vos3(250000000u));
}

static void test_wait_states_start_at_zero_hz_and_step_past_40_and_60_mhz(void)
{
    /* The table starts at 0 Hz: no clock and the slowest clock take WS0. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_flash_ws_vos3(0u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_flash_ws_vos3(1u));
    /* One hertz past each 20 MHz step takes the next wait state. */
    TEST_ASSERT_EQUAL_UINT8(2u, tfw_h5_flash_ws_vos3(40000001u));
    TEST_ASSERT_EQUAL_UINT8(3u, tfw_h5_flash_ws_vos3(60000001u));
}

/* -------------------------------------------------------------------- IWDG */

static void test_four_seconds_from_32_khz_is_divider_32_reload_3999(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 128000 ticks; /4, /8 and /16 leave more than 4096; /32 leaves 4000. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(32000u, 4u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(3u, pr);
    TEST_ASSERT_EQUAL_UINT16(3999u, rl);
}

static void test_the_finest_divider_is_taken(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 32000 ticks / 4 = 8000; / 8 = 4000. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(32000u, 1u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(1u, pr);
    TEST_ASSERT_EQUAL_UINT16(3999u, rl);
}

static void test_the_longest_period_takes_the_last_divider(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 3200000 ticks / 1024 = 3125; / 512 = 6250 does not fit. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(32000u, 100u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(8u, pr);
    TEST_ASSERT_EQUAL_UINT16(3124u, rl);
}

static void test_a_period_no_divider_reaches_is_refused_untouched(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 32000000 ticks / 1024 = 31250: past the 12-bit reload. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_iwdg_timing(32000u, 1000u, &pr, &rl));
    /* No tick at all: nothing to reload to. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_iwdg_timing(32000u, 0u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(0xEEu, pr);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, rl);
}

static void test_a_reload_of_0xfff_fits_its_divider(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 16384 ticks / 4 = 4096: reload 4095, the 12-bit RLR's last value. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(16384u, 1u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(0u, pr);
    TEST_ASSERT_EQUAL_UINT16(4095u, rl);

    pr = 0xEEu;
    rl = 0xEEEEu;
    /* 16388 ticks / 4 = 4097 does not fit; / 8 = 2048, reload 2047. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(16388u, 1u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(1u, pr);
    TEST_ASSERT_EQUAL_UINT16(2047u, rl);

    pr = 0xEEu;
    rl = 0xEEEEu;
    /* 4194304 ticks / 512 = 8192 does not fit; / 1024 = 4096, reload 4095. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(4194304u, 1u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(8u, pr);
    TEST_ASSERT_EQUAL_UINT16(4095u, rl);

    pr = 0xEEu;
    rl = 0xEEEEu;
    /* 4195328 ticks / 1024 = 4097: one past the last divider's reach. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_iwdg_timing(4195328u, 1u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(0xEEu, pr);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, rl);
}

static void test_no_lsi_clock_is_refused_untouched(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 0 Hz * 4 s = 0 ticks: nothing to reload to. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_iwdg_timing(0u, 4u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(0xEEu, pr);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, rl);
}

static void test_a_single_tick_is_reload_zero_on_the_finest_divider(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 4 Hz * 1 s / 4 = 1 tick: reload 0 on divider code 0. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(4u, 1u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(0u, pr);
    TEST_ASSERT_EQUAL_UINT16(0u, rl);

    pr = 0xEEu;
    rl = 0xEEEEu;
    /* 7 Hz * 1 s / 4 = 1.75 truncates to one tick. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_iwdg_timing(7u, 1u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(0u, pr);
    TEST_ASSERT_EQUAL_UINT16(0u, rl);
}

static void test_a_period_whose_ticks_pass_32_bits_is_refused_not_wrapped(void)
{
    uint8_t  pr = 0xEEu;
    uint16_t rl = 0xEEEEu;

    /* 32 kHz * 134218 s = 4294976000, 8704 past 2^32: wrapped in 32 bits
     * it would arm divider code 0, reload 2175 (about 68 ms). */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_iwdg_timing(32000u, 134218u, &pr, &rl));
    /* 65537 * 65537 = 4295098369, 131073 past 2^32: wrapped it would be
     * divider code 3, reload 4095. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_iwdg_timing(65537u, 65537u, &pr, &rl));
    TEST_ASSERT_EQUAL_UINT8(0xEEu, pr);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, rl);
}

/* -------------------------------------------------------------------- GPIO */

static void test_bank_bases_are_st_s(void)
{
    /* GPIOA_BASE_NS, GPIOF_BASE_NS and GPIOI_BASE_NS in stm32h573xx.h. */
    TEST_ASSERT_EQUAL_HEX32(0x42020000u, tfw_h5_gpio_base(0x42020000u, 0x400u, 0u));
    TEST_ASSERT_EQUAL_HEX32(0x42021400u, tfw_h5_gpio_base(0x42020000u, 0x400u, 5u));
    TEST_ASSERT_EQUAL_HEX32(0x42022000u, tfw_h5_gpio_base(0x42020000u, 0x400u, 8u));
}

static void test_a_two_bit_field_keeps_its_neighbours(void)
{
    /* Reset MODER of a bank: every pin analog (0b11). */
    TEST_ASSERT_EQUAL_HEX32(0xFFEBFFFFu, tfw_h5_field2(tfw_h5_field2(0xFFFFFFFFu, 9u, 2u), 10u, 2u));
    TEST_ASSERT_EQUAL_HEX32(0x00000001u, tfw_h5_field2(0u, 0u, 1u));
    TEST_ASSERT_EQUAL_HEX32(0x40000000u, tfw_h5_field2(0u, 15u, 1u));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFF3u, tfw_h5_field2(0xFFFFFFFFu, 1u, 0u));
    /* A value wider than the field is cut to it, not spilled into pin 1. */
    TEST_ASSERT_EQUAL_HEX32(0x00000003u, tfw_h5_field2(0u, 0u, 7u));
}

static void test_a_four_bit_field_is_the_pins_index_in_its_eight(void)
{
    /* PA9 and PA10 to AF7 in AFRH: shifts 4 and 8. */
    TEST_ASSERT_EQUAL_HEX32(0x00000770u, tfw_h5_field4(tfw_h5_field4(0u, 9u, 7u), 10u, 7u));
    /* Back to AF0, the rest of the register kept. */
    TEST_ASSERT_EQUAL_HEX32(0x1234500Fu, tfw_h5_field4(tfw_h5_field4(0x1234577Fu, 9u, 0u), 10u, 0u));
    TEST_ASSERT_EQUAL_HEX32(0x70000000u, tfw_h5_field4(0u, 7u, 7u));
    TEST_ASSERT_EQUAL_HEX32(0x70000000u, tfw_h5_field4(0u, 15u, 7u));
    TEST_ASSERT_EQUAL_HEX32(0x0000000Fu, tfw_h5_field4(0u, 0u, 0x1Fu));
}

static void test_tone_psc_arr_1khz(void)
{
    uint16_t psc = 0xEEEEu;
    uint16_t arr = 0xEEEEu;

    /* 1 kHz toggles 2000 times a second: 64 MHz / 2000 = 32000 ticks per
     * match, inside the 16-bit counter undivided. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(64000000u, 1000u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0u, psc);
    TEST_ASSERT_EQUAL_UINT16(31999u, arr);
}

static void test_tone_takes_the_finest_prescaler(void)
{
    uint16_t psc = 0u;
    uint16_t arr = 0u;

    /* 440 Hz: 72727 ticks a match, past 16 bits; /2 gives 36364 (rounded). */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(64000000u, 440u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(1u, psc);
    TEST_ASSERT_EQUAL_UINT16(36363u, arr);
    /* 20 Hz: 1600000 ticks; 1600000 / 65536 needs /25, leaving 64000. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(64000000u, 20u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(24u, psc);
    TEST_ASSERT_EQUAL_UINT16(63999u, arr);
    /* The wire's top, 65535 Hz: 488.3 ticks, rounded to 488. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(64000000u, 65535u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0u, psc);
    TEST_ASSERT_EQUAL_UINT16(487u, arr);
    /* 1 Hz, the wire's bottom: 32000000 ticks, /489 leaves 65440. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(64000000u, 1u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(488u, psc);
    TEST_ASSERT_EQUAL_UINT16(65439u, arr);
}

static void test_tone_a_rate_the_timer_cannot_reach_is_refused_untouched(void)
{
    uint16_t psc = 0xEEEEu;
    uint16_t arr = 0xEEEEu;

    /* No frequency. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_tone_psc_arr(64000000u, 0u, &psc, &arr));
    /* Past half the clock: under two counts a match. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_tone_psc_arr(64000000u, 40000000u, &psc, &arr));
    /* The widest clock at 1 Hz still fits: /32768, inside the prescaler. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(0xFFFFFFFFu, 1u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(32767u, psc);
    psc = 0xEEEEu;
    arr = 0xEEEEu;
    /* One count a match: the counter cannot toggle at the clock's half. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_tone_psc_arr(1000u, 1000u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, psc);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, arr);
}

static void test_tone_a_match_that_rounds_past_the_counter_takes_the_next_prescaler(void)
{
    uint16_t psc = 0xEEEEu;
    uint16_t arr = 0xEEEEu;

    /* 65536.5 rounds to 65537: past the counter, so /2 and 32768 counts. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(131073u, 1u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(1u, psc);
    TEST_ASSERT_EQUAL_UINT16(32767u, arr);
    psc = 0xEEEEu;
    arr = 0xEEEEu;
    /* Exactly 65536 counts a match: /1 fills the counter. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(131072u, 1u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0u, psc);
    TEST_ASSERT_EQUAL_UINT16(0xFFFFu, arr);
}

static void test_tone_a_rate_above_the_timer_clock_is_refused_untouched(void)
{
    uint16_t psc = 0xEEEEu;
    uint16_t arr = 0xEEEEu;

    /* The match rounds to 0: the divider floors at /1, the count is refused. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_tone_psc_arr(1000u, 2000u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, psc);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, arr);
    /* No timer clock at all. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_tone_psc_arr(0u, 1u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, psc);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, arr);
}

/* The fastest rate the counter can toggle at is two counts a match, ARR 1:
 * a third of the clock rounds to 2 and is taken; a hair past it rounds to 1
 * and is refused. */
static void test_tone_two_counts_a_match_is_the_fastest_rate_taken(void)
{
    uint16_t psc = 0xEEEEu;
    uint16_t arr = 0xEEEEu;

    /* 64 MHz / (2 * 16 MHz): exactly 2 counts a match. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(64000000u, 16000000u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0u, psc);
    TEST_ASSERT_EQUAL_UINT16(1u, arr);
    psc = 0xEEEEu;
    arr = 0xEEEEu;
    /* 21333333 Hz: 1.50000002 counts a match, rounded to 2. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_h5_tone_psc_arr(64000000u, 21333333u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0u, psc);
    TEST_ASSERT_EQUAL_UINT16(1u, arr);
    psc = 0xEEEEu;
    arr = 0xEEEEu;
    /* 21333334 Hz: 1.49999995 counts a match, rounded to 1: refused untouched. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_h5_tone_psc_arr(64000000u, 21333334u, &psc, &arr));
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, psc);
    TEST_ASSERT_EQUAL_UINT16(0xEEEEu, arr);
}

/* ------------------------------------------------------------ busy-wait spins */

static void test_spins_at_64_mhz_are_64_a_microsecond(void)
{
    TEST_ASSERT_EQUAL_UINT32(1280u, tfw_h5_spins_us(64000000u, 20u));
    TEST_ASSERT_EQUAL_UINT32(640000u, tfw_h5_spins_us(64000000u, 10000u));
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_spins_us(64000000u, 0u));
}

/* The wait is never shorter than asked (h5_calc.h): a clock that is not a
 * whole MHz rounds its spins up, never down to a short or zero wait. */
static void test_spins_round_a_clock_that_is_not_whole_mhz_up(void)
{
    TEST_ASSERT_EQUAL_UINT32(3u, tfw_h5_spins_us(1500000u, 2u));
    TEST_ASSERT_EQUAL_UINT32(1u, tfw_h5_spins_us(999999u, 1u));
    TEST_ASSERT_EQUAL_UINT32(2u, tfw_h5_spins_us(1000001u, 1u));
}

/* A product past 32 bits saturates at the longest wait, never wraps short. */
static void test_spins_past_32_bits_saturate_not_wrap(void)
{
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, tfw_h5_spins_us(0xFFFFFFFFu, 0xFFFFFFFFu));
}

/* ------------------------------------------------- the MDIO and ADC dividers */

/* The part's highest core clock. */
#define HCLK_MAX_HZ 250000000uL

static void test_mdc_is_at_most_2_5_mhz_at_every_clock(void)
{
    static const uint8_t div[] = { 42u, 62u, 16u, 26u, 102u, 124u };
    /* Each range's first clock and its code: HAL_ETH_SetMDIOClockRange's. */
    static const struct {
        uint32_t from_hz;
        uint32_t code;
    } range[] = {
        { 20000000u, 2u }, { 35000000u, 3u }, { 60000000u, 0u },
        { 100000000u, 1u }, { 150000000u, 4u }, { 250000000u, 5u },
    };

    for (uint32_t hz = 1000000u; hz <= HCLK_MAX_HZ; hz += 1000000u) {
        /* The top of each MHz too, where a range ends. */
        for (uint32_t clk = hz - 1u; clk <= hz; clk++) {
            uint32_t code = tfw_h5_mdio_cr(clk);

            TEST_ASSERT_LESS_THAN_UINT32(sizeof div, code);
            TEST_ASSERT_LESS_OR_EQUAL_UINT32(2500000u * div[code], clk);
        }
    }
    for (size_t i = 0u; i < sizeof range / sizeof range[0]; i++) {
        TEST_ASSERT_EQUAL_UINT32(range[i].code, tfw_h5_mdio_cr(range[i].from_hz));
        if (i != 0u) {
            TEST_ASSERT_EQUAL_UINT32(range[i - 1u].code,
                                     tfw_h5_mdio_cr(range[i].from_hz - 1u));
        }
    }
    /* The clocks the board runs at: by 42 on the HSI, by 102 under TF-M. */
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_mdio_cr(64000000u));
    TEST_ASSERT_EQUAL_UINT32(4u, tfw_h5_mdio_cr(240000000u));
}

static void test_the_adc_clock_is_no_faster_than_32_mhz(void)
{
    static const uint8_t div[] = { 1u, 2u, 4u, 6u, 8u, 10u, 12u, 16u };

    for (uint32_t hz = 1000000u; hz <= HCLK_MAX_HZ; hz += 1000000u) {
        for (uint32_t clk = hz; clk <= hz + 1u; clk++) {
            uint32_t code = tfw_h5_adc_presc(clk);

            TEST_ASSERT_LESS_THAN_UINT32(sizeof div, code);
            TEST_ASSERT_LESS_OR_EQUAL_UINT32(32000000u * div[code], clk);
            if (code != 0u) {   /* and no slower than that asks */
                TEST_ASSERT_GREATER_THAN_UINT32(32000000u * div[code - 1u], clk);
            }
            /* The four ADC clocks before ADEN, in core cycles. */
            TEST_ASSERT_EQUAL_UINT32(4u * div[code], tfw_h5_adc_cal_en_spins(clk));
        }
    }
    /* By 2 on the HSI, 32 MHz; by 8 under TF-M, 30 MHz. */
    TEST_ASSERT_EQUAL_UINT32(1u, tfw_h5_adc_presc(64000000u));
    TEST_ASSERT_EQUAL_UINT32(4u, tfw_h5_adc_presc(240000000u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_brr_at_the_session_rate_is_556);
    RUN_TEST(test_brr_rounds_to_the_nearest);
    RUN_TEST(test_brr_holds_the_usarts_range);
    RUN_TEST(test_brr_refuses_a_zero_rate);
    RUN_TEST(test_brr_does_not_overflow_at_the_widest_inputs);
    RUN_TEST(test_brr_rounds_a_half_up_and_checks_its_range_after_rounding);
    RUN_TEST(test_wait_states_step_every_20_mhz);
    RUN_TEST(test_the_hsi_needs_three_wait_states);
    RUN_TEST(test_a_clock_past_vos3_has_no_setting);
    RUN_TEST(test_wait_states_start_at_zero_hz_and_step_past_40_and_60_mhz);
    RUN_TEST(test_four_seconds_from_32_khz_is_divider_32_reload_3999);
    RUN_TEST(test_the_finest_divider_is_taken);
    RUN_TEST(test_the_longest_period_takes_the_last_divider);
    RUN_TEST(test_a_period_no_divider_reaches_is_refused_untouched);
    RUN_TEST(test_a_reload_of_0xfff_fits_its_divider);
    RUN_TEST(test_no_lsi_clock_is_refused_untouched);
    RUN_TEST(test_a_single_tick_is_reload_zero_on_the_finest_divider);
    RUN_TEST(test_a_period_whose_ticks_pass_32_bits_is_refused_not_wrapped);
    RUN_TEST(test_bank_bases_are_st_s);
    RUN_TEST(test_a_two_bit_field_keeps_its_neighbours);
    RUN_TEST(test_a_four_bit_field_is_the_pins_index_in_its_eight);
    RUN_TEST(test_tone_psc_arr_1khz);
    RUN_TEST(test_tone_takes_the_finest_prescaler);
    RUN_TEST(test_tone_a_rate_the_timer_cannot_reach_is_refused_untouched);
    RUN_TEST(test_tone_a_match_that_rounds_past_the_counter_takes_the_next_prescaler);
    RUN_TEST(test_tone_a_rate_above_the_timer_clock_is_refused_untouched);
    RUN_TEST(test_tone_two_counts_a_match_is_the_fastest_rate_taken);
    RUN_TEST(test_spins_at_64_mhz_are_64_a_microsecond);
    RUN_TEST(test_spins_round_a_clock_that_is_not_whole_mhz_up);
    RUN_TEST(test_spins_past_32_bits_saturate_not_wrap);
    RUN_TEST(test_mdc_is_at_most_2_5_mhz_at_every_clock);
    RUN_TEST(test_the_adc_clock_is_no_faster_than_32_mhz);
    return UNITY_END();
}
