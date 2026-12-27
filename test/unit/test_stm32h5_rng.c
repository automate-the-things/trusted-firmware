/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5 RNG read's own error recovery (hal_rng.c tfw_h5_rng_read(),
 * #599): a word after one recovered latched error is returned, an error that
 * comes straight back is reported without a second recovery, and a zero word
 * after a recovery is refused with the caller's word left as it was. A word
 * read while a seed error latches is dropped and read again after one
 * recovery; a clock error after the read keeps the word.
 */
#include <stdint.h>

#include "unity.h"

#include "soc_regs.h"

/*
 * Scripted RNG_SR. Every RNG_SR access goes through rng_sr_cell(): it first
 * commits the previous access (a cell that no longer holds what was staged
 * was written: log it, and give its unused script value to the next access),
 * then stages the next script value, tagged with the access number in bits
 * 8-23, in the SR cell and returns its index. A driver write copies an older
 * read's tag, so it never equals the staged value. The script's last value
 * repeats. RNG_CR and RNG_DR are plain cells.
 */
#define SR_CELL   4u
#define SR_TAG(n) (((n) & 0xFFFFu) << 8)
#define SR_MAX    16u
#define WR_MAX    8u

static volatile uint32_t regs[8];
static uint32_t sr_script[SR_MAX];
static uint32_t sr_len, sr_pos, sr_seq, sr_staged, sr_armed;
static uint32_t sr_drdy_at;     /* not 0: DRDY from this access on, 0 before */
static uint32_t sr_writes[WR_MAX];
static uint32_t sr_nwrites;                 /* may exceed WR_MAX: overflow */

static void rng_sr_commit(void)
{
    if (sr_armed && regs[SR_CELL] != sr_staged) {
        if (sr_nwrites < WR_MAX) {
            sr_writes[sr_nwrites] = regs[SR_CELL];
        }
        sr_nwrites++;
        sr_pos--;
    }
    sr_armed = 0u;
}

static uint32_t rng_sr_cell(void)
{
    rng_sr_commit();
    sr_seq++;
    if (sr_drdy_at != 0u) {
        sr_staged = (sr_seq >= sr_drdy_at ? TFW_H5_RNG_SR_DRDY : 0u) | SR_TAG(sr_seq);
    } else {
        sr_staged = sr_script[sr_pos < sr_len ? sr_pos : sr_len - 1u] | SR_TAG(sr_seq);
    }
    sr_pos++;
    regs[SR_CELL] = sr_staged;
    sr_armed = 1u;
    return SR_CELL;
}

#undef TFW_H5_RNG_SR_IX
#define TFW_H5_RNG_SR_IX (rng_sr_cell())

/* Each RNG_CR access that finds CONDRST set is counted, so the driver's
 * set-then-clear pulse shows as one. */
static uint32_t cr_pulses;

/* cr_hold: after a pulse, this many RNG_CR accesses read CONDRST still set
 * (the conditioning reset not done yet); each held access is let go at the
 * next one, so a held read is not counted as a pulse. */
static uint32_t cr_hold, cr_held;

static uint32_t rng_cr_cell(void)
{
    if (cr_held != 0u) {
        regs[0] &= ~TFW_H5_RNG_CR_CONDRST;
        cr_held = 0u;
    }
    if ((regs[0] & TFW_H5_RNG_CR_CONDRST) != 0u) {
        cr_pulses++;
    } else if (cr_pulses != 0u && cr_hold != 0u) {
        regs[0] |= TFW_H5_RNG_CR_CONDRST;
        cr_hold--;
        cr_held = 1u;
    }
    return 0u;
}

#undef TFW_H5_RNG_CR_IX
#define TFW_H5_RNG_CR_IX (rng_cr_cell())
#include "hal_rng.c"

#define DRDY TFW_H5_RNG_SR_DRDY
#define CEIS TFW_H5_RNG_SR_CEIS
#define SEIS TFW_H5_RNG_SR_SEIS
#define SECS TFW_H5_RNG_SR_SECS
#define OUT0 0xA5A5A5A5u
#define CECS TFW_H5_RNG_SR_CECS

static volatile uint32_t rcc_cr, rcc_ahb2enr;
static const tfw_h5_rng_t rng = { regs, &rcc_cr, &rcc_ahb2enr };

/* The script: the init's status read (DRDY), then the read's statuses. */
static void script(uint32_t a, uint32_t b, uint32_t c)
{
    sr_script[0] = DRDY;
    sr_script[1] = a;
    sr_script[2] = b;
    sr_script[3] = c;
    sr_len = 4u;
}

static int run_read(uint32_t dr, uint32_t *out)
{
    int rc;

    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_init(&rng));
    regs[TFW_H5_RNG_DR_IX] = dr;
    rc = tfw_h5_rng_read(&rng, out);
    rng_sr_commit();                        /* the last access may be a write */
    return rc;
}

void setUp(void)
{
    for (uint32_t i = 0u; i < 8u; i++) {
        regs[i] = 0u;
    }
    for (uint32_t i = 0u; i < WR_MAX; i++) {
        sr_writes[i] = 0u;
    }
    sr_len = sr_pos = sr_seq = sr_staged = sr_armed = sr_nwrites = 0u;
    sr_drdy_at = 0u;
    cr_pulses = 0u;
    cr_hold = cr_held = 0u;
    rcc_cr = TFW_H5_RCC_CR_HSI48RDY;
    rcc_ahb2enr = 0u;
}

void tearDown(void) {}

static void check_one_recovery_returns_word(uint32_t latched)
{
    uint32_t out = OUT0;

    setUp();
    script(latched | DRDY, DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);
    TEST_ASSERT_EQUAL_HEX32(0u, sr_writes[0] & (CEIS | SEIS));
    TEST_ASSERT_EQUAL_HEX32(DRDY, sr_writes[0] & DRDY);
    TEST_ASSERT_EQUAL_HEX32(0u, regs[TFW_H5_RNG_CR_IX] & TFW_H5_RNG_CR_CONDRST);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_RNG_CR_RNGEN,
                            regs[TFW_H5_RNG_CR_IX] & TFW_H5_RNG_CR_RNGEN);
}

static void test_a_read_recovers_one_latched_error_and_returns_the_word(void)
{
    check_one_recovery_returns_word(CEIS);
    check_one_recovery_returns_word(SEIS);  /* with the CONDRST pulse */
}

static void
test_an_error_that_comes_back_after_a_recovery_is_reported_not_recovered_again(void)
{
    uint32_t out = OUT0;

    script(CEIS | DRDY, DRDY, CEIS | DRDY);  /* the last one repeats */
    TEST_ASSERT_EQUAL_INT(-1, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(OUT0, out);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);  /* one recovery, no more */
}

static void test_a_zero_word_after_a_recovery_is_refused_and_leaves_out(void)
{
    uint32_t out = OUT0;

    script(CEIS | DRDY, DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(-1, run_read(0u, &out));
    TEST_ASSERT_EQUAL_HEX32(OUT0, out);
}

/*
 * After the DR read: RNG_SR is looked at again, and a word taken while a seed
 * error latches is dropped and read again after one recovery, as ST's HAL
 * does. A clock error there keeps the word.
 */
static void check_seed_error_after_read_drops_word(uint32_t after)
{
    uint32_t out = OUT0;

    setUp();
    script(DRDY, after | DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);  /* one recovery */
    TEST_ASSERT_EQUAL_HEX32(0u, sr_writes[0] & SEIS);
    TEST_ASSERT_EQUAL_HEX32(0u, regs[TFW_H5_RNG_CR_IX] & TFW_H5_RNG_CR_CONDRST);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_RNG_CR_RNGEN,
                            regs[TFW_H5_RNG_CR_IX] & TFW_H5_RNG_CR_RNGEN);
}

static void
test_a_seed_error_latched_by_the_read_drops_the_word_and_recovers_once(void)
{
    check_seed_error_after_read_drops_word(SEIS);
}

static void
test_a_seed_error_after_the_read_that_stays_is_reported_and_leaves_out(void)
{
    uint32_t out = OUT0;

    script(DRDY, SEIS | DRDY, SEIS | DRDY);  /* the last one repeats */
    TEST_ASSERT_EQUAL_INT(-1, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(OUT0, out);
}

static void test_a_seed_error_now_after_the_read_drops_the_word(void)
{
    /* SECS alone would be written back unchanged, which is not logged. */
    check_seed_error_after_read_drops_word(SECS | SEIS);
}

static void test_a_clock_error_after_the_read_keeps_the_word(void)
{
    uint32_t out = OUT0;

    script(DRDY, CEIS | DRDY, CEIS | DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(0u, sr_nwrites);
}

/* The word's one recovery was spent at the top (a clock error before the
 * word was ready): a seed error the read then latches is reported, not
 * recovered a second time and the next word returned. */
static void
test_a_seed_error_after_the_read_once_an_error_was_recovered_is_reported(void)
{
    uint32_t out = OUT0;

    sr_script[0] = DRDY;                    /* init */
    sr_script[1] = CEIS | DRDY;             /* top-branch recovery */
    sr_script[2] = DRDY;                    /* its poll */
    sr_script[3] = DRDY;                    /* word ready, DR read */
    sr_script[4] = SEIS | DRDY;             /* seed error after the read */
    sr_script[5] = DRDY;
    sr_script[6] = DRDY;
    sr_len = 7u;
    TEST_ASSERT_EQUAL_INT(-1, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(OUT0, out);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);  /* one recovery, no more */
}

/* The word's one recovery was spent on a seed error after the read: the
 * same error after the next read is reported, not recovered again. */
static void
test_a_second_seed_error_after_a_read_is_reported_not_recovered_again(void)
{
    uint32_t out = OUT0;

    sr_script[0] = DRDY;                    /* init */
    sr_script[1] = DRDY;                    /* word ready, DR read */
    sr_script[2] = SEIS | DRDY;             /* seed error: recovery 1 */
    sr_script[3] = DRDY;                    /* its poll */
    sr_script[4] = DRDY;                    /* word ready again */
    sr_script[5] = SEIS | DRDY;             /* seed error again */
    sr_script[6] = DRDY;
    sr_script[7] = DRDY;
    sr_len = 8u;
    TEST_ASSERT_EQUAL_INT(-1, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(OUT0, out);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);  /* one recovery, no more */
    TEST_ASSERT_EQUAL_HEX32(0u, regs[TFW_H5_RNG_CR_IX] & TFW_H5_RNG_CR_CONDRST);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_RNG_CR_RNGEN,
                            regs[TFW_H5_RNG_CR_IX] & TFW_H5_RNG_CR_RNGEN);
}

static void
test_a_flag_still_latched_at_the_recovery_poll_is_cleared_again(void)
{
    uint32_t out = OUT0;

    /* CEIS: recovery 1 clears it; its poll still reads CEIS latched (the
     * error itself gone), so the flag is cleared a second time. */
    script(CEIS | DRDY, CEIS | DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(2u, sr_nwrites);
    TEST_ASSERT_EQUAL_HEX32(0u, sr_writes[0] & (CEIS | SEIS));
    TEST_ASSERT_EQUAL_HEX32(0u, sr_writes[1] & (CEIS | SEIS));
    TEST_ASSERT_EQUAL_HEX32(DRDY, sr_writes[1] & DRDY);
}

static void
test_a_word_not_ready_yet_is_waited_for_not_taken(void)
{
    uint32_t out = OUT0;

    script(0u, 0u, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(0u, sr_nwrites);
    /* RNG_SR reads: init, 0, 0, DRDY, and the one after the DR read. */
    TEST_ASSERT_EQUAL_UINT32(5u, sr_seq);
}

static void
test_a_word_taken_while_only_a_seed_error_is_set_is_read_again(void)
{
    uint32_t out = OUT0;

    /* SECS after the DR read, SEIS not latched yet: the word is dropped,
     * the RNG recovered, and the next word taken. */
    script(DRDY, SECS | DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    /* RNG_SR reads: init, DRDY, SECS after the read, the recovery's write,
     * its poll, DRDY, and the one after the second DR read. */
    TEST_ASSERT_EQUAL_UINT32(7u, sr_seq);
    TEST_ASSERT_EQUAL_HEX32(0u, regs[TFW_H5_RNG_CR_IX] & TFW_H5_RNG_CR_CONDRST);
}

/* hal_rng.c lines 37 and 74: a seed error that is current (SECS) before SEIS
 * has latched is still a seed error. The init that finds SECS alone recovers
 * it with one CONDRST pulse and succeeds; a read whose first status is SECS
 * alone takes the same one pulse, then the word. */
static void
test_a_seed_error_not_latched_yet_still_takes_the_condrst_pulse(void)
{
    uint32_t out = OUT0;

    sr_script[0] = SECS | DRDY;             /* the init's read: SECS alone */
    sr_script[1] = DRDY;                    /* the recovery's poll */
    sr_len = 2u;
    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_init(&rng));
    rng_sr_commit();
    TEST_ASSERT_EQUAL_UINT32(1u, cr_pulses);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);
    TEST_ASSERT_EQUAL_UINT32(3u, sr_seq);   /* read, write, poll */
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_RNG_CR_RNGEN,
                            regs[TFW_H5_RNG_CR_IX] & (TFW_H5_RNG_CR_RNGEN | TFW_H5_RNG_CR_CONDRST));

    setUp();
    script(SECS | DRDY, DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(1u, cr_pulses);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);
    /* RNG_SR: init, SECS, the write, its poll, DRDY, the one after DR. */
    TEST_ASSERT_EQUAL_UINT32(6u, sr_seq);
}

static void
test_a_clock_error_still_set_at_the_recovery_poll_is_waited_out(void)
{
    uint32_t out = OUT0;

    /* CEIS latched: recovery; its first poll still reads CECS (the clock
     * error now), so it polls again before the word is taken. */
    sr_script[0] = DRDY;
    sr_script[1] = CEIS | DRDY;
    sr_script[2] = CECS | CEIS | DRDY;
    sr_script[3] = DRDY;
    sr_script[4] = DRDY;
    sr_script[5] = DRDY;
    sr_len = 6u;
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);
    /* RNG_SR reads: init, CEIS, the write, two polls, DRDY, and the one
     * after the DR read. */
    TEST_ASSERT_EQUAL_UINT32(7u, sr_seq);
}

/* HSI48 never reports ready: the init gives up before the RNG is clocked or
 * enabled, and RNG_SR is never read. */
static void
test_an_init_that_never_sees_hsi48_ready_fails_and_leaves_the_rng_off(void)
{
    script(DRDY, DRDY, DRDY);
    rcc_cr = 0u;                            /* HSI48RDY never comes */
    rcc_ahb2enr = 0x00000001u;              /* GPIOA */
    TEST_ASSERT_EQUAL_INT(-1, tfw_h5_rng_init(&rng));
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_RCC_CR_HSI48ON, rcc_cr);
    TEST_ASSERT_EQUAL_HEX32(0x00000001u, rcc_ahb2enr);
    TEST_ASSERT_EQUAL_HEX32(0u, regs[TFW_H5_RNG_CR_IX]);
    TEST_ASSERT_EQUAL_UINT32(0u, sr_seq);
}

/* RM0481 RNG seed-error recovery: a seed error is cleared by setting and then
 * clearing CONDRST; a clock error alone needs no conditioning reset. */
static void test_a_seed_error_pulses_condrst_once_and_a_clock_error_never(void)
{
    uint32_t out = OUT0;

    script(SEIS | DRDY, DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_UINT32(1u, cr_pulses);

    setUp();
    script(CEIS | DRDY, DRDY, DRDY);
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_UINT32(0u, cr_pulses);
}

/* Other owners' bits already set in RCC_CR, RCC_AHB2ENR and RNG_CR: the init
 * adds only HSI48ON, the RNG clock enable and RNGEN. */
static void test_init_sets_only_its_own_clock_bits_and_rngen(void)
{
    script(DRDY, DRDY, DRDY);
    rcc_cr = TFW_H5_RCC_CR_HSI48RDY | 0x00000100u;   /* HSION */
    rcc_ahb2enr = 0x00010001u;                       /* GPIOA, ADC */
    regs[TFW_H5_RNG_CR_IX] = 0x00000008u;            /* IE */
    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_init(&rng));
    rng_sr_commit();
    TEST_ASSERT_EQUAL_HEX32(0x00003100u, rcc_cr);
    TEST_ASSERT_EQUAL_HEX32(0x00050001u, rcc_ahb2enr);
    TEST_ASSERT_EQUAL_HEX32(0x0000000Cu, regs[TFW_H5_RNG_CR_IX]);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_seq);   /* one RNG_SR read */
    TEST_ASSERT_EQUAL_UINT32(0u, sr_nwrites);
}

/* hal_rng.c lines 73-76: a flag latched by an earlier try is recovered by the
 * init, not reported. A seed error left latched (SEIS alone) takes one
 * CONDRST pulse and one RNG_SR write that clears it, and the init succeeds;
 * a clock error left latched (CEIS alone) takes the write and no pulse. Both
 * leave RNGEN set and CONDRST clear. */
static void test_an_init_that_finds_a_flag_left_latched_recovers_it_and_succeeds(void)
{
    sr_script[0] = SEIS | DRDY;             /* the init's read: left latched */
    sr_script[1] = DRDY;                    /* the recovery's poll */
    sr_len = 2u;
    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_init(&rng));
    rng_sr_commit();
    TEST_ASSERT_EQUAL_UINT32(1u, cr_pulses);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);
    TEST_ASSERT_EQUAL_HEX32(0u, sr_writes[0] & (CEIS | SEIS));
    TEST_ASSERT_EQUAL_HEX32(DRDY, sr_writes[0] & DRDY);
    TEST_ASSERT_EQUAL_UINT32(3u, sr_seq);   /* read, write, poll */
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_RNG_CR_RNGEN,
                            regs[TFW_H5_RNG_CR_IX] & (TFW_H5_RNG_CR_RNGEN | TFW_H5_RNG_CR_CONDRST));

    setUp();
    sr_script[0] = CEIS | DRDY;
    sr_script[1] = DRDY;
    sr_len = 2u;
    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_init(&rng));
    rng_sr_commit();
    TEST_ASSERT_EQUAL_UINT32(0u, cr_pulses);
    TEST_ASSERT_EQUAL_UINT32(1u, sr_nwrites);
    TEST_ASSERT_EQUAL_HEX32(0u, sr_writes[0] & (CEIS | SEIS));
    TEST_ASSERT_EQUAL_UINT32(3u, sr_seq);
}

/* The read waits at most 100000 RNG_SR polls for DRDY. RNG_SR access 1 is
 * the init's, so the read's poll k is access k + 1: a word ready on poll
 * 100000 (access 100001) is taken, with the one status read after DR; one
 * ready a poll later is past the bound, so the read fails after exactly
 * 100000 polls and leaves the caller's word alone. */
static void test_the_read_gives_up_on_drdy_after_100000_polls(void)
{
    uint32_t out = OUT0;

    sr_drdy_at = 100001u;
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(100002u, sr_seq);

    setUp();
    out = OUT0;
    sr_drdy_at = 100002u;
    TEST_ASSERT_EQUAL_INT(-1, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(OUT0, out);
    TEST_ASSERT_EQUAL_UINT32(100001u, sr_seq);
    TEST_ASSERT_EQUAL_UINT32(0u, sr_nwrites);
}

/* hal_rng.c line 45: after a seed error's CONDRST pulse the recovery waits,
 * for at most 100000 polls, until CONDRST reads 0 (RM0481: the conditioning
 * reset is done). CONDRST still set on the first 99999 polls and clear on
 * poll 100000 is waited out and the word taken; set on all 100000 fails the
 * read with the caller's word left alone, the RNG_SR status clean throughout. */
static void test_a_condrst_still_set_holds_the_recovery_for_at_most_100000_polls(void)
{
    uint32_t out = OUT0;

    script(SEIS | DRDY, DRDY, DRDY);
    cr_hold = 99999u;
    TEST_ASSERT_EQUAL_INT(0, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(0x5eed1234u, out);
    TEST_ASSERT_EQUAL_UINT32(1u, cr_pulses);
    /* RNG_SR: init, SEIS, the write, 100000 polls, DRDY, the one after DR. */
    TEST_ASSERT_EQUAL_UINT32(100005u, sr_seq);

    setUp();
    out = OUT0;
    script(SEIS | DRDY, DRDY, DRDY);
    cr_hold = 100000u;
    TEST_ASSERT_EQUAL_INT(-1, run_read(0x5eed1234u, &out));
    TEST_ASSERT_EQUAL_HEX32(OUT0, out);
    TEST_ASSERT_EQUAL_UINT32(1u, cr_pulses);
    /* RNG_SR: init, SEIS, the write, 100000 polls and no more. */
    TEST_ASSERT_EQUAL_UINT32(100003u, sr_seq);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_read_recovers_one_latched_error_and_returns_the_word);
    RUN_TEST(test_an_error_that_comes_back_after_a_recovery_is_reported_not_recovered_again);
    RUN_TEST(test_a_zero_word_after_a_recovery_is_refused_and_leaves_out);
    RUN_TEST(test_a_seed_error_latched_by_the_read_drops_the_word_and_recovers_once);
    RUN_TEST(test_a_seed_error_after_the_read_that_stays_is_reported_and_leaves_out);
    RUN_TEST(test_a_seed_error_now_after_the_read_drops_the_word);
    RUN_TEST(test_a_clock_error_after_the_read_keeps_the_word);
    RUN_TEST(test_a_seed_error_after_the_read_once_an_error_was_recovered_is_reported);
    RUN_TEST(test_a_second_seed_error_after_a_read_is_reported_not_recovered_again);
    RUN_TEST(test_a_flag_still_latched_at_the_recovery_poll_is_cleared_again);
    RUN_TEST(test_a_word_not_ready_yet_is_waited_for_not_taken);
    RUN_TEST(test_a_word_taken_while_only_a_seed_error_is_set_is_read_again);
    RUN_TEST(test_a_seed_error_not_latched_yet_still_takes_the_condrst_pulse);
    RUN_TEST(test_a_clock_error_still_set_at_the_recovery_poll_is_waited_out);
    RUN_TEST(test_an_init_that_never_sees_hsi48_ready_fails_and_leaves_the_rng_off);
    RUN_TEST(test_a_seed_error_pulses_condrst_once_and_a_clock_error_never);
    RUN_TEST(test_init_sets_only_its_own_clock_bits_and_rngen);
    RUN_TEST(test_an_init_that_finds_a_flag_left_latched_recovers_it_and_succeeds);
    RUN_TEST(test_the_read_gives_up_on_drdy_after_100000_polls);
    RUN_TEST(test_a_condrst_still_set_holds_the_recovery_for_at_most_100000_polls);
    return UNITY_END();
}
