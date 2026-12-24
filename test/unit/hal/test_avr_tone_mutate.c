/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * src/hal/avr/hal_tone.c, register-level (#163).
 *
 * Timer2's TCCR2A, TCCR2B and OCR2A go through tfw_avr_reg() into regs[]; the
 * pin's DDR goes through _SFR_MEM8 into mem[], a model of data memory diffed
 * against a snapshot after each call. Every access is checked to fall inside
 * an ATOMIC_BLOCK. The compare values are worked by hand at 16 MHz, clk/64,
 * toggling once per match: top = 16e6 / (128 * hz) - 1, truncated.
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"

#include "tfw/hal.h"
#include "avr/io.h"

#define MEM 0x100u

static uint8_t mem[MEM], before[MEM];
static uint8_t regs[TFW_AVR_REGS];
static uint8_t ocr2a_buf;   /* OCR2A's buffer; regs[] holds the compare unit's value */
static int     atomic_depth, atomic_blocks, outside_atomic;

volatile uint8_t *tfw_avr_reg(unsigned id)
{
    TEST_ASSERT_TRUE_MESSAGE(id == TFW_AVR_TCCR2A || id == TFW_AVR_TCCR2B || id == TFW_AVR_OCR2A ||
                             id == TFW_AVR_TCNT2,
                             "hal_tone.c touched a register outside Timer2");
    if (atomic_depth == 0) {
        outside_atomic++;
    }
    /* With WGM20 set (a PWM mode, as hal_pwm.c leaves Timer2) OCR2A is double
     * buffered: a write lands in the buffer and reaches the compare unit only
     * at TOP on a running clock. hal_tone.c writes with the clock stopped, so
     * a write made in PWM mode never reaches the compare unit at all. */
    if (id == TFW_AVR_OCR2A && (regs[TFW_AVR_TCCR2A] & 0x01u) != 0u) {
        return &ocr2a_buf;
    }
    return &regs[id];
}

volatile uint8_t *tfw_avr_mem(unsigned addr)
{
    TEST_ASSERT_TRUE(addr < MEM);
    if (atomic_depth == 0) {
        outside_atomic++;
    }
    return &mem[addr];
}

volatile uint16_t *tfw_avr_mem16(unsigned addr)
{
    (void)addr;
    TEST_FAIL_MESSAGE("hal_tone.c made a word access");
    return 0;
}

int tfw_avr_atomic_enter(void)
{
    atomic_depth++;
    atomic_blocks++;
    return 1;
}

int tfw_avr_atomic_leave(void)
{
    atomic_depth--;
    return 0;
}

/* OC2A: PB3 on a 328P (PINB 0x23), PB4 on a 2560 (the same PINB). */
static const tfw_pinref_t oc2a_328p = { 0x23u, 3u };
static const tfw_pinref_t oc2a_2560 = { 0x23u, 4u };

#define TCCR2A_SEED 0x15u   /* no PWM pin connected, other bits a pattern */
#define TCCR2B_SEED 0x5Au
#define OCR2A_SEED  0xC3u
#define TCNT2_SEED  0xF0u   /* above every top the fast tones use */
#define OCR2A_BUF_SEED 0x3Cu

static void fill(void)
{
    unsigned i;

    for (i = 0u; i < MEM; i++) {
        mem[i] = (uint8_t)(i * 7u + 3u);
    }
    mem[0x24u] = 0x00u;                       /* DDRB: every pin an input */
    memcpy(before, mem, sizeof mem);
    memset(regs, 0, sizeof regs);
    regs[TFW_AVR_TCCR2A] = TCCR2A_SEED;
    regs[TFW_AVR_TCCR2B] = TCCR2B_SEED;
    regs[TFW_AVR_OCR2A]  = OCR2A_SEED;
    regs[TFW_AVR_TCNT2]  = TCNT2_SEED;
    ocr2a_buf            = OCR2A_BUF_SEED;
    atomic_depth = atomic_blocks = outside_atomic = 0;
}

static void only_changed(unsigned a)
{
    unsigned i;

    for (i = 0u; i < MEM; i++) {
        if (i != a) {
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(before[i], mem[i], "a stray write");
        }
    }
}

void setUp(void) {}

/* The tone's own record outlives a case. */
void tearDown(void) { (void)tfw_hal_tone_stop(); }

static const struct {
    uint16_t hz;
    uint8_t  top;
} in_range[] = {
    { 487u, 255u },      /* the lowest reachable: 256.67 -> 256, - 1 */
    { 488u, 255u },
    { 489u, 254u },
    { 1000u, 124u },
    { 4400u, 27u },      /* 28.40 -> 28, - 1 */
    { 20000u, 5u },
    { 62500u, 1u },
    { 65535u, 0u },      /* 1.90 -> 1, - 1: the top of the uint16_t */
};

static void test_start_sets_ctc_toggle_and_top(void)
{
    const tfw_pinref_t *pins[] = { &oc2a_328p, &oc2a_2560 };
    unsigned            p, i;

    for (p = 0u; p < 2u; p++) {
        for (i = 0u; i < sizeof in_range / sizeof in_range[0]; i++) {
            fill();
            mem[0x24u] = before[0x24u] = 0x41u;       /* other outputs kept */
            TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(pins[p], in_range[i].hz));
            TEST_ASSERT_EQUAL_HEX8((uint8_t)(0x41u | (1u << pins[p]->bit)), mem[0x24u]);
            only_changed(0x24u);
            TEST_ASSERT_EQUAL_HEX8(0x42u, regs[TFW_AVR_TCCR2A]);   /* COM2A0 | WGM21 */
            TEST_ASSERT_EQUAL_HEX8(0x04u, regs[TFW_AVR_TCCR2B]);   /* CS22 */
            TEST_ASSERT_EQUAL_UINT8(in_range[i].top, regs[TFW_AVR_OCR2A]);
            TEST_ASSERT_EQUAL_INT(1, atomic_blocks);
            TEST_ASSERT_EQUAL_INT(0, outside_atomic);
            TEST_ASSERT_EQUAL_INT(0, atomic_depth);
        }
    }
}

static void test_start_below_reach_is_range_and_touches_nothing(void)
{
    static const uint16_t low[] = { 1u, 100u, 244u, 486u };   /* 486: top 256 */
    unsigned              i;

    for (i = 0u; i < sizeof low / sizeof low[0]; i++) {
        fill();
        TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_hal_tone_start(&oc2a_328p, low[i]));
        only_changed(MEM);
        TEST_ASSERT_EQUAL_HEX8(TCCR2A_SEED, regs[TFW_AVR_TCCR2A]);
        TEST_ASSERT_EQUAL_HEX8(TCCR2B_SEED, regs[TFW_AVR_TCCR2B]);
        TEST_ASSERT_EQUAL_HEX8(OCR2A_SEED, regs[TFW_AVR_OCR2A]);
        TEST_ASSERT_EQUAL_INT(0, atomic_blocks);
    }
}

static void sound(uint16_t hz)
{
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_328p, hz));
    regs[TFW_AVR_TCNT2] = 100u;
    memcpy(before, mem, sizeof mem);
    atomic_blocks = 0;
}

static void check_stopped(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x00u, regs[TFW_AVR_TCCR2A]);      /* pin and CTC mode */
    TEST_ASSERT_EQUAL_HEX8(0x00u, regs[TFW_AVR_TCCR2B]);
    TEST_ASSERT_EQUAL_UINT8(124u, regs[TFW_AVR_OCR2A]);       /* left alone */
    TEST_ASSERT_EQUAL_UINT8(100u, regs[TFW_AVR_TCNT2]);       /* left alone */
    only_changed(MEM);                                        /* pin left as it was */
    TEST_ASSERT_EQUAL_INT(1, atomic_blocks);
    TEST_ASSERT_EQUAL_INT(0, outside_atomic);
    TEST_ASSERT_EQUAL_INT(0, atomic_depth);
}

static void test_stop_frees_timer2(void)
{
    fill();
    sound(1000u);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_stop());
    check_stopped();
}

static void test_start_zero_hz_is_stop(void)
{
    fill();
    sound(1000u);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_328p, 0u));
    check_stopped();
}

/* Timer2 as src/hal/avr/hal_pwm.c runs it: phase-correct at clk/64, with one
 * of its two pins connected. */
static void load_pwm(uint8_t com)
{
    fill();
    regs[TFW_AVR_TCCR2A] = (uint8_t)(com | 0x01u);
    regs[TFW_AVR_TCCR2B] = 0x04u;
}

static void check_pwm_runs(uint8_t com)
{
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(com | 0x01u), regs[TFW_AVR_TCCR2A]);
    TEST_ASSERT_EQUAL_HEX8(0x04u, regs[TFW_AVR_TCCR2B]);
    TEST_ASSERT_EQUAL_HEX8(OCR2A_SEED, regs[TFW_AVR_OCR2A]);
    TEST_ASSERT_EQUAL_HEX8(OCR2A_BUF_SEED, ocr2a_buf);
    TEST_ASSERT_EQUAL_HEX8(TCNT2_SEED, regs[TFW_AVR_TCNT2]);
    only_changed(MEM);                                        /* no direction bit */
    TEST_ASSERT_EQUAL_INT(0, atomic_depth);
    TEST_ASSERT_EQUAL_INT(0, outside_atomic);
}

static const uint8_t timer2_pwm_pins[] = { 0x80u, 0x20u, 0xA0u };   /* COM2A1, COM2B1, both */

static void test_tone_start_with_a_timer2_pwm_pin_connected_is_busy(void)
{
    unsigned i;

    for (i = 0u; i < sizeof timer2_pwm_pins; i++) {
        load_pwm(timer2_pwm_pins[i]);
        TEST_ASSERT_EQUAL_INT(TFW_ERR_BUSY, tfw_hal_tone_start(&oc2a_328p, 1000u));
        check_pwm_runs(timer2_pwm_pins[i]);
        /* The refused start left no tone to stop. */
        TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_stop());
        check_pwm_runs(timer2_pwm_pins[i]);
    }
}

static void test_tone_stop_with_no_tone_leaves_timer2_alone(void)
{
    unsigned i;

    for (i = 0u; i < sizeof timer2_pwm_pins; i++) {
        load_pwm(timer2_pwm_pins[i]);
        TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_stop());
        TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_328p, 0u));
        check_pwm_runs(timer2_pwm_pins[i]);
    }
}

/* CTC misses a compare value below the running count: the counter runs on to
 * 0xFF and wraps first. Start must leave the count at zero, below any top. */
static void test_start_clears_the_count_so_a_lower_top_is_not_missed(void)
{
    fill();
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_328p, 4400u));
    TEST_ASSERT_EQUAL_HEX8(0x00u, regs[TFW_AVR_TCNT2]);
    TEST_ASSERT_EQUAL_UINT8(27u, regs[TFW_AVR_OCR2A]);
    TEST_ASSERT_EQUAL_HEX8(0x04u, regs[TFW_AVR_TCCR2B]);     /* CS22: clock on */
    TEST_ASSERT_EQUAL_INT(1, atomic_blocks);
    TEST_ASSERT_EQUAL_INT(0, outside_atomic);
    TEST_ASSERT_EQUAL_INT(0, atomic_depth);
}

/* Retune up in pitch while a lower tone sounds: the count is mid-period of
 * the old top 124, above the new top 27. */
static void test_retune_down_to_a_lower_top_clears_the_count(void)
{
    fill();
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_328p, 1000u));
    regs[TFW_AVR_TCNT2] = 100u;
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_328p, 4400u));
    TEST_ASSERT_EQUAL_HEX8(0x00u, regs[TFW_AVR_TCNT2]);
    TEST_ASSERT_EQUAL_UINT8(27u, regs[TFW_AVR_OCR2A]);
    TEST_ASSERT_EQUAL_INT(0, outside_atomic);
}

/* After PWM_WRITE with duty 0 the pin is disconnected and WGM20 stays set: the
 * compare value is double buffered. Start must select CTC (unbuffered) before
 * it writes the top, or the tone keeps the PWM duty as its compare value. */
static void test_a_tone_after_pwm_on_timer2_takes_its_own_top(void)
{
    fill();
    regs[TFW_AVR_TCCR2A] = 0x01u;   /* PWM stopped: COM2A1 cleared, WGM20 kept */
    regs[TFW_AVR_OCR2A]  = 200u;    /* the duty in the compare unit */
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_328p, 4400u));
    TEST_ASSERT_EQUAL_UINT8(27u, regs[TFW_AVR_OCR2A]);
    TEST_ASSERT_EQUAL_HEX8(OCR2A_BUF_SEED, ocr2a_buf);       /* nothing went to the buffer */
    TEST_ASSERT_EQUAL_HEX8(0x42u, regs[TFW_AVR_TCCR2A]);     /* COM2A0 | WGM21: CTC */
    TEST_ASSERT_EQUAL_HEX8(0x04u, regs[TFW_AVR_TCCR2B]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_sets_ctc_toggle_and_top);
    RUN_TEST(test_start_below_reach_is_range_and_touches_nothing);
    RUN_TEST(test_stop_frees_timer2);
    RUN_TEST(test_start_zero_hz_is_stop);
    RUN_TEST(test_tone_start_with_a_timer2_pwm_pin_connected_is_busy);
    RUN_TEST(test_tone_stop_with_no_tone_leaves_timer2_alone);
    RUN_TEST(test_start_clears_the_count_so_a_lower_top_is_not_missed);
    RUN_TEST(test_retune_down_to_a_lower_top_clears_the_count);
    RUN_TEST(test_a_tone_after_pwm_on_timer2_takes_its_own_top);
    return UNITY_END();
}
