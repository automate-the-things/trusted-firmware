/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * src/hal/avr/hal_pwm.c, register-level (#163).
 *
 * A PWM channel is a TCCRnA address, an OCR address, the COMnx1 bit and
 * whether the timer is 16-bit. Byte registers go through _SFR_MEM8 into mem[],
 * a model of data memory diffed against a snapshot after each call; a word
 * register goes through _SFR_MEM16, which the suite records as one access so
 * a 16-bit OCR written as two bytes, or as one byte, fails. Every access is
 * checked to fall inside an ATOMIC_BLOCK.
 *
 * src/hal/avr/hal_tone.c is linked too, and its Timer2 registers land in the
 * same mem[], so the cases that share Timer2 run the real tone (#1712).
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"

#include "tfw/hal.h"
#include "avr/io.h"

#define MEM 0x100u

static uint8_t  mem[MEM], before[MEM];
static uint16_t word;
static unsigned word_addr, word_accesses;
static int      atomic_depth, atomic_blocks, outside_atomic;

#define TCCR0A_ADDR 0x44u
#define TCCR0B_ADDR 0x45u
#define TCCR1B_ADDR 0x81u
#define TCCR2A_ADDR 0xB0u
#define TCCR2B_ADDR 0xB1u
#define TCNT2_ADDR  0xB2u
#define OCR2A_ADDR  0xB3u

volatile uint8_t *tfw_avr_mem(unsigned addr)
{
    TEST_ASSERT_TRUE(addr < MEM);
    if (atomic_depth == 0) {
        outside_atomic++;
    }
    return &mem[addr];
}

/* hal_tone.c names Timer2's registers; hal_pwm.c names none. */
volatile uint8_t *tfw_avr_reg(unsigned id)
{
    switch (id) {
    case TFW_AVR_TCCR2A: return tfw_avr_mem(TCCR2A_ADDR);
    case TFW_AVR_TCCR2B: return tfw_avr_mem(TCCR2B_ADDR);
    case TFW_AVR_TCNT2:  return tfw_avr_mem(TCNT2_ADDR);
    case TFW_AVR_OCR2A:  return tfw_avr_mem(OCR2A_ADDR);
    default:
        TEST_FAIL_MESSAGE("a fixed register outside Timer2");
        return 0;
    }
}

volatile uint16_t *tfw_avr_mem16(unsigned addr)
{
    if (atomic_depth == 0) {
        outside_atomic++;
    }
    word_addr = addr;
    word_accesses++;
    return &word;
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

/* Timer0 OC0A on a 328P (TCCR0A 0x44, OCR0A 0x47, COM0A1 7), Timer2 OC2B
 * (0xB0, 0xB4, COM2B1 5) and OC2A (0xB3, COM2A1 7), and Timer1 OC1A, 16-bit
 * (0x80, 0x88, COM1A1 7). */
static const tfw_pwmref_t t0a = { 0x44u, 0x47u, 7u, 0u };
static const tfw_pwmref_t t2b = { 0xB0u, 0xB4u, 5u, 0u };
static const tfw_pwmref_t t2a = { 0xB0u, 0xB3u, 7u, 0u };
static const tfw_pwmref_t t1a = { 0x80u, 0x88u, 7u, 1u };
static const tfw_pwmref_t t1c = { 0x80u, 0x8Cu, 3u, 1u };   /* COM1C1 on a 2560 */

/* OC2A's pin on a 328P: PB3, PINB 0x23. */
static const tfw_pinref_t oc2a_pin = { 0x23u, 3u };

#define CLK64_8BIT  0x04u   /* CS22 */
#define CLK64_16BIT 0x03u   /* CS11 | CS10 */

static void fill(void)
{
    unsigned i;

    for (i = 0u; i < MEM; i++) {
        mem[i] = (uint8_t)(i * 5u + 1u);
    }
    memcpy(before, mem, sizeof mem);
    word          = 0xEEEEu;
    word_addr     = 0u;
    word_accesses = 0u;
    atomic_depth = atomic_blocks = outside_atomic = 0;
}

static void only_changed(unsigned a, unsigned b, unsigned c)
{
    unsigned i;

    for (i = 0u; i < MEM; i++) {
        if (i != a && i != b && i != c) {
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(before[i], mem[i], "a stray write");
        }
    }
}

static void preset(unsigned addr, uint8_t value)
{
    mem[addr] = before[addr] = value;
}

void setUp(void) { fill(); }

/* The tone's own record outlives a case. */
void tearDown(void) { (void)tfw_hal_tone_stop(); }

static const uint8_t duties[] = { 0u, 1u, 0x7Fu, 0x80u, 0xFFu };

static void test_write_8bit_connects_pin_and_sets_ocr(void)
{
    unsigned d;

    for (d = 0u; d < sizeof duties; d++) {
        fill();
        preset(TCCR2A_ADDR, 0x80u);                   /* OC2A under PWM, kept */
        TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_pwm_write(&t2b, duties[d]));
        TEST_ASSERT_EQUAL_HEX8(0xA1u, mem[TCCR2A_ADDR]);   /* COM2A1 | COM2B1 | WGM20 */
        TEST_ASSERT_EQUAL_HEX8(CLK64_8BIT, mem[TCCR2B_ADDR]);
        TEST_ASSERT_EQUAL_HEX8(duties[d], mem[t2b.ocr]);
        TEST_ASSERT_EQUAL_UINT(0u, word_accesses);
        only_changed(TCCR2A_ADDR, TCCR2B_ADDR, t2b.ocr);
        TEST_ASSERT_EQUAL_INT(1, atomic_blocks);
        TEST_ASSERT_EQUAL_INT(0, outside_atomic);
    }
}

static void test_write_16bit_is_one_word_store(void)
{
    const tfw_pwmref_t *ch[] = { &t1a, &t1c };
    unsigned            c, d;

    for (c = 0u; c < 2u; c++) {
        for (d = 0u; d < sizeof duties; d++) {
            const tfw_pwmref_t *p = ch[c];

            fill();
            TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_pwm_write(p, duties[d]));
            TEST_ASSERT_EQUAL_HEX8((uint8_t)(before[p->tccra] | (1u << p->com_bit) | 0x01u),
                                   mem[p->tccra]);
            TEST_ASSERT_EQUAL_UINT(1u, word_accesses);
            TEST_ASSERT_EQUAL_HEX(p->ocr, word_addr);
            TEST_ASSERT_EQUAL_HEX16(duties[d], word);         /* high byte zero */
            TEST_ASSERT_EQUAL_HEX8(CLK64_16BIT, mem[TCCR1B_ADDR]);
            only_changed(p->tccra, TCCR1B_ADDR, 0xFFFFu);     /* no byte to OCR */
            TEST_ASSERT_EQUAL_INT(1, atomic_blocks);
            TEST_ASSERT_EQUAL_INT(0, outside_atomic);
        }
    }
}

static void test_stop_disconnects_only_its_pin(void)
{
    const tfw_pwmref_t *ch[] = { &t0a, &t2b, &t1a, &t1c };
    unsigned            c;

    for (c = 0u; c < 4u; c++) {
        const tfw_pwmref_t *p = ch[c];

        fill();
        mem[p->tccra]    = 0xFFu;
        before[p->tccra] = 0xFFu;
        TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_pwm_stop(p));
        TEST_ASSERT_EQUAL_HEX8((uint8_t)~(1u << p->com_bit), mem[p->tccra]);
        TEST_ASSERT_EQUAL_UINT(0u, word_accesses);            /* duty left alone */
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(before[p->tccra + 1u], mem[p->tccra + 1u],
                                       "stop changed the clock");
        only_changed(p->tccra, 0xFFFFu, 0xFFFFu);
        TEST_ASSERT_EQUAL_INT(1, atomic_blocks);
        TEST_ASSERT_EQUAL_INT(0, outside_atomic);
    }
}

/* Timer0 as src/hal/avr/hal_tick.c leaves it: CTC, clk/64, 250 counts. */
static void test_write_on_a_timer_in_ctc_mode_is_busy_and_changes_nothing(void)
{
    preset(TCCR0A_ADDR, 0x02u);
    preset(TCCR0B_ADDR, 0x03u);
    preset(t0a.ocr, 249u);
    TEST_ASSERT_EQUAL_INT(TFW_ERR_BUSY, tfw_hal_pwm_write(&t0a, 0x80u));
    TEST_ASSERT_EQUAL_UINT(0u, word_accesses);
    only_changed(0xFFFFu, 0xFFFFu, 0xFFFFu);
    TEST_ASSERT_EQUAL_INT(0, atomic_depth);
    TEST_ASSERT_EQUAL_INT(0, outside_atomic);
}

static void test_write_on_timer2_during_a_tone_is_busy(void)
{
    const tfw_pwmref_t *ch[] = { &t2a, &t2b };
    unsigned            c;

    for (c = 0u; c < 2u; c++) {
        fill();
        preset(TCCR2A_ADDR, 0u);
        TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_pin, 1000u));
        memcpy(before, mem, sizeof mem);
        TEST_ASSERT_EQUAL_INT(TFW_ERR_BUSY, tfw_hal_pwm_write(ch[c], 0x80u));
        only_changed(0xFFFFu, 0xFFFFu, 0xFFFFu);              /* the tone sounds on */
        TEST_ASSERT_EQUAL_INT(0, atomic_depth);
        TEST_ASSERT_EQUAL_INT(0, outside_atomic);
    }
}

static void test_write_on_timer2_after_no_tone_is_phase_correct_at_clk_64(void)
{
    preset(TCCR2A_ADDR, 0u);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_start(&oc2a_pin, 1000u));
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_tone_stop());
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_hal_pwm_write(&t2b, 0x80u));
    TEST_ASSERT_EQUAL_HEX8(0x21u, mem[TCCR2A_ADDR]);          /* COM2B1 | WGM20 */
    TEST_ASSERT_EQUAL_HEX8(CLK64_8BIT, mem[TCCR2B_ADDR]);
    TEST_ASSERT_EQUAL_HEX8(0x80u, mem[t2b.ocr]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_write_8bit_connects_pin_and_sets_ocr);
    RUN_TEST(test_write_16bit_is_one_word_store);
    RUN_TEST(test_stop_disconnects_only_its_pin);
    RUN_TEST(test_write_on_a_timer_in_ctc_mode_is_busy_and_changes_nothing);
    RUN_TEST(test_write_on_timer2_during_a_tone_is_busy);
    RUN_TEST(test_write_on_timer2_after_no_tone_is_phase_correct_at_clk_64);
    return UNITY_END();
}
