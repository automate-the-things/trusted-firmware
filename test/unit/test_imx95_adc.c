/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The i.MX 95 M7's SAR ADC (src/hal/cortex-m/imx95/hal_adc.c) against a
 * register model of the block, since QEMU has no i.MX 95 (SPEC row `imx95`).
 *
 * The driver reaches its registers the way the SoC's other HAL files do,
 * through TFW_CM_REG, which test/model/cortex-m/cm_regs.h sends to
 * tfw_imx95_model_reg(). This file defines that function itself, for the ADC
 * alone (test/model/imx95_model.c is not linked): the block's registers live
 * in an array here, and each call first settles what the previous access set
 * in motion (power-down, calibration, a conversion, a write-1-to-clear), as
 * a lazy model must, since C gives an lvalue no hook on a read or a write.
 *
 * Built twice: test_imx95_adc with a block at TEST_ADC_BASE, and
 * test_imx95_adc_nobase with TFW_IMX95_ADC_BASE zero, where no register may
 * be touched.
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "tfw/hal.h"
#include "tfw/config.h"
#include "imx95_model.h"
#include "sar_adc.h"

#define TEST_ADC_BASE 0x40AD0000uL
#define NREGS (0x400u / 4u)

enum cal_mode { CAL_PASS, CAL_FAIL, CAL_HANG };
/* PD_STUCK: PWDN never reaches POWER_DOWN; PD_STUCK_AFTER_CAL: it does
 * until a calibration has run, then never again */
enum pd_mode { PD_SETTLES, PD_STUCK, PD_STUCK_AFTER_CAL };

static uint32_t regs[NREGS];
static uint32_t other;              /* any address outside the block */
static unsigned touches;            /* every call, in or out of the block */
static unsigned out_of_block;
static enum cal_mode cal;
static unsigned cal_runs;
static int cal_at_bus_clock;        /* ADCLKSE when the calibration ran */
static int conv_hang;
static enum pd_mode pd;
static unsigned conversions;
static uint16_t sample[TFW_IMX95_ADC_CHANNELS];
static unsigned conv_delay;         /* accesses a started conversion takes */
static unsigned cal_delay;          /* accesses a started calibration stays busy */
static unsigned pd_delay;           /* MSR reads a power-down still shows not reached */

/* ISR and CEOCFR0 are write-1-to-clear. An access to either is handed this
 * latch, not the register: it holds the flags plus W1C_MARK, a bit the
 * driver never writes. At the next access, a latch that lost the mark was
 * written, and only the bits written as 1 clear; one that kept it was only
 * read. */
#define W1C_MARK 0x80000000uL
static uint32_t w1c_latch;
static uint32_t w1c_off;            /* the register latched; 0: none */

#define R(off) regs[(off) / 4u]

static void w1c_apply(void)
{
    if (w1c_off != 0u && !(w1c_latch & W1C_MARK)) {
        R(w1c_off) &= ~w1c_latch;
    }
    w1c_off = 0u;
}

static void settle(void)
{
    uint32_t mcr = R(TFW_IMX95_ADC_MCR);
    uint32_t msr = R(TFW_IMX95_ADC_MSR) & ~TFW_IMX95_ADC_MSR_ADCSTATUS;
    int stuck = pd == PD_STUCK || (pd == PD_STUCK_AFTER_CAL && cal_runs > 0u);

    msr |= ((mcr & TFW_IMX95_ADC_MCR_PWDN) && !stuck && pd_delay == 0u)
               ? TFW_IMX95_ADC_STATUS_POWER_DOWN
               : TFW_IMX95_ADC_STATUS_IDLE;
    if ((mcr & TFW_IMX95_ADC_MCR_CALSTART) && !(mcr & TFW_IMX95_ADC_MCR_PWDN)) {
        if (cal == CAL_HANG) {
            msr |= TFW_IMX95_ADC_MSR_CALBUSY;
        } else if (cal_delay > 0u) {
            cal_delay--;                /* still calibrating */
            msr |= TFW_IMX95_ADC_MSR_CALBUSY;
        } else {
            cal_runs++;
            cal_at_bus_clock = (mcr & TFW_IMX95_ADC_MCR_ADCLKSE) != 0u;
            mcr &= ~TFW_IMX95_ADC_MCR_CALSTART;
            msr &= ~(TFW_IMX95_ADC_MSR_CALBUSY | TFW_IMX95_ADC_MSR_CALFAIL);
            if (cal == CAL_FAIL) {
                msr |= TFW_IMX95_ADC_MSR_CALFAIL;
                R(TFW_IMX95_ADC_CALSTAT) = 0x00010000u;
            }
        }
    }
    if ((mcr & TFW_IMX95_ADC_MCR_NSTART) && !(mcr & TFW_IMX95_ADC_MCR_PWDN) &&
        !conv_hang && conv_delay > 0u) {
        conv_delay--;                   /* still converting: no flag moves */
    } else if ((mcr & TFW_IMX95_ADC_MCR_NSTART) &&
               !(mcr & TFW_IMX95_ADC_MCR_PWDN) && !conv_hang) {
        uint32_t mask = R(TFW_IMX95_ADC_NCMR0);

        conversions++;
        if (!(mcr & TFW_IMX95_ADC_MCR_MODE)) {
            mcr &= ~TFW_IMX95_ADC_MCR_NSTART;       /* one-shot: the chain ends */
        }
        /* a conversion sets flags and never clears one: only the
         * driver's write-1-to-clear does (w1c_apply) */
        for (uint32_t ch = 0u; ch < TFW_IMX95_ADC_CHANNELS; ch++) {
            if (mask & (1u << ch)) {
                /* bits above CDATA set, so a driver must mask them */
                R(TFW_IMX95_ADC_PCDR(ch)) = 0xFFFF0000uL | sample[ch];
                R(TFW_IMX95_ADC_CEOCFR0) |= 1u << ch;
            }
        }
        R(TFW_IMX95_ADC_ISR) |= TFW_IMX95_ADC_ISR_EOC | TFW_IMX95_ADC_ISR_ECH;
    }
    R(TFW_IMX95_ADC_MCR) = mcr;
    R(TFW_IMX95_ADC_MSR) = msr;
}

volatile uint32_t *tfw_imx95_model_reg(uintptr_t addr)
{
    touches++;
    w1c_apply();
    settle();
    if (addr == TEST_ADC_BASE + TFW_IMX95_ADC_MSR && pd_delay > 0u &&
        (R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_PWDN)) {
        pd_delay--;                     /* this read still sees it powering down */
    }
    if (addr == TEST_ADC_BASE + TFW_IMX95_ADC_ISR ||
        addr == TEST_ADC_BASE + TFW_IMX95_ADC_CEOCFR0) {
        w1c_off = (uint32_t)(addr - TEST_ADC_BASE);
        w1c_latch = R(w1c_off) | W1C_MARK;
        return (volatile uint32_t *)&w1c_latch;
    }
    if (addr >= TEST_ADC_BASE && addr < TEST_ADC_BASE + 4u * NREGS) {
        return (volatile uint32_t *)&regs[(addr - TEST_ADC_BASE) / 4u];
    }
    out_of_block++;
    return (volatile uint32_t *)&other;
}

void setUp(void)
{
    memset(regs, 0, sizeof regs);
    /* out of reset the block is powered down (imx93_adc.c powers it up) */
    R(TFW_IMX95_ADC_MCR) = TFW_IMX95_ADC_MCR_PWDN | TFW_IMX95_ADC_MCR_ADCLKSE;
    R(TFW_IMX95_ADC_MSR) = TFW_IMX95_ADC_STATUS_POWER_DOWN;
    other = 0u;
    touches = 0u;
    out_of_block = 0u;
    cal = CAL_PASS;
    cal_runs = 0u;
    cal_at_bus_clock = 0;
    conv_hang = 0;
    pd = PD_SETTLES;
    conversions = 0u;
    conv_delay = 0u;
    cal_delay = 0u;
    pd_delay = 0u;
    w1c_off = 0u;
    for (unsigned ch = 0u; ch < TFW_IMX95_ADC_CHANNELS; ch++) {
        sample[ch] = (uint16_t)(0x100u * ch + 0x23u);
    }
}

void tearDown(void) {}

#if TFW_IMX95_ADC_BASE != 0

static void test_adc_read_channel0(void)
{
    uint16_t raw = 0u;

    sample[0] = 0x0ABCu;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0ABCu, raw);
    TEST_ASSERT_EQUAL_UINT(1u, conversions);
    TEST_ASSERT_EQUAL_UINT(0u, out_of_block);
}

static void test_init_powers_up_and_calibrates_once(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL_UINT(1u, cal_runs);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_PWDN);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_CALSTART);
    /* imx93_adc.c: calibrate at bus clock / 2, then convert at the bus clock */
    TEST_ASSERT_FALSE(cal_at_bus_clock);
    TEST_ASSERT_TRUE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_ADCLKSE);
}

static void test_a_read_on_each_channel(void)
{
    uint16_t raw;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    for (uint8_t ch = 0u; ch < TFW_ADC_COUNT; ch++) {
        sample[ch] = (uint16_t)(0x0F00u | (0x11u * ch));
        raw = 0xFFFFu;
        TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(ch, &raw));
        TEST_ASSERT_EQUAL_HEX16(sample[ch], raw);
        /* one channel in the mask, one-shot mode */
        TEST_ASSERT_EQUAL_HEX32(1u << ch, R(TFW_IMX95_ADC_NCMR0));
        TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_MODE);
        /* polled: no interrupt unmasked */
        TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_IMX95_ADC_IMR));
        TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_IMX95_ADC_CIMR0));
    }
    TEST_ASSERT_EQUAL_UINT(TFW_ADC_COUNT, conversions);
}

static void test_a_channel_out_of_range(void)
{
    uint16_t raw = 0x5A5Au;
    unsigned before;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    before = touches;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_hal_adc_read((uint8_t)TFW_ADC_COUNT, &raw));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_hal_adc_read(0xFFu, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(before, touches);
}

static void test_a_calibration_that_never_completes(void)
{
    uint16_t raw = 0x5A5Au;
    unsigned before;

    cal = CAL_HANG;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_init());
    /* init returned, so main() boots; every read answers the failure */
    cal = CAL_PASS;
    before = touches;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(before, touches);
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

static void test_a_block_that_never_powers_down_is_not_calibrated(void)
{
    uint16_t raw = 0x5A5Au;
    unsigned before;

    pd = PD_STUCK;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_init());
    /* calibration starts only from power-down */
    TEST_ASSERT_EQUAL_UINT(0u, cal_runs);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_CALSTART);
    pd = PD_SETTLES;
    before = touches;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(before, touches);
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

static void test_a_block_that_will_not_power_down_after_calibrating_times_out(void)
{
    uint16_t raw = 0x5A5Au;

    pd = PD_STUCK_AFTER_CAL;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL_UINT(1u, cal_runs);
    /* AD_CLK changes only powered down: the convert clock was never set */
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_ADCLKSE);
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

static void test_a_failed_calibration_is_recorded(void)
{
    uint16_t raw = 0u;

    cal = CAL_FAIL;
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

static void test_a_second_init_after_a_failure_recovers(void)
{
    uint16_t raw = 0u;

    cal = CAL_HANG;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_init());
    cal = CAL_PASS;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(sample[1], raw);
}

static void test_a_conversion_that_never_ends_times_out(void)
{
    uint16_t raw = 0x5A5Au;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    conv_hang = 1;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    /* the start is withdrawn, so the next read begins clean */
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_NSTART);
    conv_hang = 0;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(sample[0], raw);
}

static void test_a_stale_completion_is_not_the_new_sample(void)
{
    uint16_t raw = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    /* a previous conversion's flags and data, never cleared */
    R(TFW_IMX95_ADC_ISR) = TFW_IMX95_ADC_ISR_EOC | TFW_IMX95_ADC_ISR_ECH;
    R(TFW_IMX95_ADC_CEOCFR0) = 1u;
    R(TFW_IMX95_ADC_PCDR(0)) = 0x0111u;
    sample[0] = 0x0999u;
    conv_delay = 5u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0999u, raw);
    TEST_ASSERT_EQUAL_UINT(1u, conversions);
    /* and the read leaves no completion behind for the next one */
    w1c_apply();
    TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_IMX95_ADC_ISR));
    TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_IMX95_ADC_CEOCFR0));
}

static void test_the_references_accepted_and_refused(void)
{
    unsigned before = touches;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_set_ref(TFW_ADC_REF_VCC));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_hal_adc_set_ref(TFW_ADC_REF_EXTERNAL));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_hal_adc_set_ref(TFW_ADC_REF_INTERNAL));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_hal_adc_set_ref((tfw_adc_ref_t)7));
    TEST_ASSERT_EQUAL_UINT(before, touches);
}

static void test_a_read_before_any_init_is_refused(void)
{
    uint16_t raw = 0x5A5Au;
    unsigned before = touches;

    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(before, touches);
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

static void test_a_calibration_that_never_completes_is_left_powered_down(void)
{
    cal = CAL_HANG;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_init());
    TEST_ASSERT_TRUE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_PWDN);
    TEST_ASSERT_EQUAL_UINT(0u, cal_runs);
}

static void test_a_failed_calibration_is_left_powered_down(void)
{
    uint16_t raw = 0x5A5Au;
    unsigned before;

    cal = CAL_FAIL;
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL_UINT(1u, cal_runs);
    TEST_ASSERT_TRUE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_PWDN);
    before = touches;
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(before, touches);
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

static void test_a_read_over_a_scan_left_running_is_one_shot(void)
{
    uint16_t raw = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    /* a block left in scan mode by whatever ran before */
    R(TFW_IMX95_ADC_MCR) |= TFW_IMX95_ADC_MCR_MODE;
    sample[0] = 0x0777u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0777u, raw);
    TEST_ASSERT_EQUAL_UINT(1u, conversions);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_MODE);
    /* the model ends the chain only in one-shot */
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_NSTART);
}

static void test_a_read_masks_interrupts_left_unmasked(void)
{
    uint16_t raw = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    R(TFW_IMX95_ADC_IMR) = TFW_IMX95_ADC_ISR_EOC | TFW_IMX95_ADC_ISR_ECH;
    R(TFW_IMX95_ADC_CIMR0) = 0xFFu;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(sample[1], raw);
    TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_IMX95_ADC_IMR));
    TEST_ASSERT_EQUAL_HEX32(0u, R(TFW_IMX95_ADC_CIMR0));
}

static void test_a_read_keeps_only_the_twelve_data_bits(void)
{
    uint16_t raw = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    /* PCDR bits 12-15 set beside the sample: only CDATA is the sample */
    sample[0] = 0xFABCu;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0ABCu, raw);
    sample[1] = 0xF000u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0000u, raw);
    TEST_ASSERT_EQUAL_UINT(2u, conversions);
}

static void test_a_slow_conversion_inside_the_poll_bound_is_read(void)
{
    uint16_t raw = 0x5A5Au;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    sample[1] = 0x0456u;
    /* EOC rises on the 90001st poll, inside the 100000-poll bound */
    conv_delay = 90000u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0456u, raw);
    TEST_ASSERT_EQUAL_UINT(1u, conversions);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_NSTART);
}

static void test_a_conversion_ending_on_the_last_poll_is_read_one_later_is_not(void)
{
    uint16_t raw = 0x5A5Au;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    sample[1] = 0x0321u;
    /* EOC rises on the 100000th poll, the last one the bound allows */
    conv_delay = 99999u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0321u, raw);
    TEST_ASSERT_EQUAL_UINT(1u, conversions);
    /* EOC would rise on the 100001st poll, one past the bound */
    sample[1] = 0x0654u;
    conv_delay = 100000u;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0321u, raw);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_NSTART);
}

static void test_a_read_clears_its_own_channel_flag_and_no_other(void)
{
    uint16_t raw = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    /* channels 0 and 1 both flagged; the read of channel 1 clears only its own */
    R(TFW_IMX95_ADC_CEOCFR0) = (1u << 0) | (1u << 1);
    sample[1] = 0x0333u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0333u, raw);
    w1c_apply();
    TEST_ASSERT_EQUAL_HEX32(1u << 0, R(TFW_IMX95_ADC_CEOCFR0));
}

/* A read clears its channel's end-of-conversion flag before it starts, not
 * only after a sample: a conversion that never ends leaves the stale flag
 * cleared, and another channel's flag stays. */
static void test_a_timed_out_read_has_cleared_its_stale_channel_flag(void)
{
    uint16_t raw = 0x5A5Au;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    R(TFW_IMX95_ADC_CEOCFR0) = (1u << 0) | (1u << 1);
    conv_hang = 1;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    w1c_apply();
    TEST_ASSERT_EQUAL_HEX32(1u << 0, R(TFW_IMX95_ADC_CEOCFR0));
}

static void test_a_calibration_ending_on_the_last_poll_is_used(void)
{
    uint16_t raw = 0x5A5Au;

    /* CALBUSY clears on the 2000000th poll, the last one the bound allows */
    cal_delay = 1999999u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL_UINT(1u, cal_runs);
    TEST_ASSERT_EQUAL_UINT(0u, cal_delay);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_PWDN);
    TEST_ASSERT_TRUE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_ADCLKSE);
    sample[1] = 0x0246u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0246u, raw);
    TEST_ASSERT_EQUAL_UINT(1u, conversions);
}

static void test_a_calibration_one_poll_past_the_bound_times_out_powered_down(void)
{
    uint16_t raw = 0x5A5Au;

    /* CALBUSY would clear on the 2000001st poll, one past the bound */
    cal_delay = 2000000u;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_init());
    TEST_ASSERT_TRUE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_PWDN);
    /* the convert clock was never set */
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_ADCLKSE);
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

/* The power-down wait polls MSR up to ADC_POLL_POWER (100000) times: a
 * block that reports POWER_DOWN on the last poll is calibrated and read. */
static void test_a_power_down_reached_on_the_last_poll_is_waited_for(void)
{
    uint16_t raw = 0x5A5Au;

    /* POWER_DOWN shows on the 100000th MSR poll, the last the bound allows */
    pd_delay = 99999u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL_UINT(0u, pd_delay);
    TEST_ASSERT_EQUAL_UINT(1u, cal_runs);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_PWDN);
    TEST_ASSERT_TRUE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_ADCLKSE);
    sample[1] = 0x0468u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read(1u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x0468u, raw);
}

/* One poll past the bound: init times out before any calibration starts,
 * and every read answers the timeout without touching the block. */
static void test_a_power_down_one_poll_past_the_bound_is_not_calibrated(void)
{
    uint16_t raw = 0x5A5Au;
    unsigned before;

    /* POWER_DOWN would show on the 100001st poll, one past the bound */
    pd_delay = 100000u;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_init());
    TEST_ASSERT_EQUAL_UINT(0u, cal_runs);
    TEST_ASSERT_FALSE(R(TFW_IMX95_ADC_MCR) & TFW_IMX95_ADC_MCR_CALSTART);
    before = touches;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_adc_read(0u, &raw));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(before, touches);
    TEST_ASSERT_EQUAL_UINT(0u, conversions);
}

#else /* TFW_IMX95_ADC_BASE == 0 */

static void test_base_zero_touches_nothing(void)
{
    uint16_t raw = 0x5A5Au;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_init());
    for (uint8_t ch = 0u; ch < TFW_ADC_COUNT; ch++) {
        TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_hal_adc_read(ch, &raw));
    }
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_hal_adc_read(0xFFu, &raw));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_set_ref(TFW_ADC_REF_VCC));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_hal_adc_set_ref(TFW_ADC_REF_EXTERNAL));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, raw);
    TEST_ASSERT_EQUAL_UINT(0u, touches);
}

#endif

int main(void)
{
    UNITY_BEGIN();
#if TFW_IMX95_ADC_BASE != 0
    /* first: adc_state is file-static, so only this test sees no init yet */
    RUN_TEST(test_a_read_before_any_init_is_refused);
    RUN_TEST(test_adc_read_channel0);
    RUN_TEST(test_init_powers_up_and_calibrates_once);
    RUN_TEST(test_a_read_on_each_channel);
    RUN_TEST(test_a_channel_out_of_range);
    RUN_TEST(test_a_calibration_that_never_completes);
    RUN_TEST(test_a_failed_calibration_is_recorded);
    RUN_TEST(test_a_second_init_after_a_failure_recovers);
    RUN_TEST(test_a_conversion_that_never_ends_times_out);
    RUN_TEST(test_a_stale_completion_is_not_the_new_sample);
    RUN_TEST(test_the_references_accepted_and_refused);
    RUN_TEST(test_a_block_that_never_powers_down_is_not_calibrated);
    RUN_TEST(test_a_block_that_will_not_power_down_after_calibrating_times_out);
    RUN_TEST(test_a_calibration_that_never_completes_is_left_powered_down);
    RUN_TEST(test_a_failed_calibration_is_left_powered_down);
    RUN_TEST(test_a_read_over_a_scan_left_running_is_one_shot);
    RUN_TEST(test_a_read_masks_interrupts_left_unmasked);
    RUN_TEST(test_a_read_keeps_only_the_twelve_data_bits);
    RUN_TEST(test_a_slow_conversion_inside_the_poll_bound_is_read);
    RUN_TEST(test_a_conversion_ending_on_the_last_poll_is_read_one_later_is_not);
    RUN_TEST(test_a_read_clears_its_own_channel_flag_and_no_other);
    RUN_TEST(test_a_timed_out_read_has_cleared_its_stale_channel_flag);
    RUN_TEST(test_a_calibration_ending_on_the_last_poll_is_used);
    RUN_TEST(test_a_calibration_one_poll_past_the_bound_times_out_powered_down);
    RUN_TEST(test_a_power_down_reached_on_the_last_poll_is_waited_for);
    RUN_TEST(test_a_power_down_one_poll_past_the_bound_is_not_calibrated);
#else
    RUN_TEST(test_base_zero_touches_nothing);
#endif
    return UNITY_END();
}
