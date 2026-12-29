/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5's early hook in an image TF-M boots (hal_soc.c with
 * hal_clock_tfm.c, under the stm32h573i-dk profile's TFM_NS=1 defines), over a
 * register model: the watchdog is petted, FLASH_ACR WRHIGHFREQ is written, and
 * the clock, the voltage range and the wait states BL2 set are left alone.
 * boot/hal/cortex-m/test/cm_regs.h comes ahead of the real one on the include
 * path, so every TFW_CM_REG lands in tfw_cm_model_reg below.
 *
 * The model holds the two registers the hook may reach. A call for any other
 * address, the RCC's and the PWR's among them and by either alias, is recorded
 * and is a failure, read or write. A write is a value that differs at the next
 * call from the one the model left.
 */
#include <stdint.h>
#include "unity.h"
#include "cm_regs.h"
#include "tfw/config.h"
#include "hal_early.h"
#include "soc_regs.h"
#include "soc_reset.h"

#define ADDR_KR  0x40003000u
#define ADDR_ACR 0x40022000u

/* RM0481 Rev 6 FLASH_ACR: LATENCY bits 3:0, WRHIGHFREQ bits 5:4. */
#define ACR_LATENCY    0x0000000Fu
#define ACR_WRHIGHFREQ 0x00000030u

/* What BL2 leaves: LATENCY 5, WRHIGHFREQ at its reset value 1, PRFTEN. */
#define ACR_BL2 0x00000115u

#define ACR_POLLS  3u      /* the reads until a new WRHIGHFREQ shows */
#define CALL_LIMIT 1000u   /* past it the hook is taken to be stuck */
#define LOG_MAX    8u

volatile uint32_t tfw_cm_reset_mark;

struct model_write {
    uint32_t addr;
    uint32_t val;
};

static volatile uint32_t kr;
static volatile uint32_t acr;
static volatile uint32_t elsewhere;
static uint32_t acr_seen;
static uint32_t acr_pending;     /* the value written, not shown yet */
static uint32_t acr_reads;       /* reads since the write */
static uint8_t  acr_waiting;
static uint32_t calls;
static uint32_t stray_calls;
static uint32_t stray_addr;

static struct model_write model_log[LOG_MAX];
static uint32_t           model_logged;

static void model_wrote(uint32_t addr, uint32_t val)
{
    if (model_logged == LOG_MAX) {
        TEST_FAIL_MESSAGE("write log full");
    }
    model_log[model_logged].addr = addr;
    model_log[model_logged].val  = val;
    model_logged++;
}

static void model_flush(void)
{
    if (kr != 0u) {
        model_wrote(ADDR_KR, kr);
        kr = 0u;                 /* write-only: it reads 0 */
    }
    if (acr != acr_seen) {
        model_wrote(ADDR_ACR, acr);
        acr_pending = acr;
        acr         = (acr & ~ACR_WRHIGHFREQ) | (acr_seen & ACR_WRHIGHFREQ);
        acr_seen    = acr;
        acr_reads   = 0u;
        acr_waiting = 1u;
    }
}

volatile uint32_t *tfw_cm_model_reg(uint32_t addr)
{
    if (++calls > CALL_LIMIT) {
        TEST_FAIL_MESSAGE("the hook waits on a bit that never comes");
    }
    model_flush();
    if (addr == ADDR_KR) {
        return &kr;
    }
    if (addr == ADDR_ACR) {
        if (acr_waiting && ++acr_reads == ACR_POLLS) {
            acr         = acr_pending;
            acr_seen    = acr;
            acr_waiting = 0u;
        }
        return &acr;
    }
    if (stray_calls++ == 0u) {
        stray_addr = addr;
    }
    return &elsewhere;
}

/* soc_reset.c has its own test. */
tfw_reset_cause_t tfw_h5_reset_take(volatile uint32_t *rsr, uint8_t requested)
{
    (void)rsr;
    (void)requested;
    return TFW_RESET_UNKNOWN;
}

static void model_reset(uint32_t acr_value)
{
    kr           = 0u;
    acr          = acr_value;
    acr_seen     = acr_value;
    acr_pending  = acr_value;
    acr_reads    = 0u;
    acr_waiting  = 0u;
    elsewhere    = 0u;
    calls        = 0u;
    stray_calls  = 0u;
    stray_addr   = 0u;
    model_logged = 0u;
}

void setUp(void)
{
    model_reset(ACR_BL2);
}

void tearDown(void) {}

static void test_the_image_is_built_for_240_mhz(void)
{
    TEST_ASSERT_EQUAL_UINT32(240000000u, (uint32_t)TFW_CM_CPU_HZ);
}

static void test_the_watchdog_is_petted_first(void)
{
    tfw_cm_soc_early();
    model_flush();

    TEST_ASSERT_EQUAL_UINT32(2u, model_logged);
    TEST_ASSERT_EQUAL_HEX32(ADDR_KR, model_log[0].addr);
    TEST_ASSERT_EQUAL_HEX32(0x0000AAAAu, model_log[0].val);
}

/* No RCC and no PWR register is read or written, so HCLK, its prescalers and
 * the voltage range stay BL2's; the one FLASH_ACR write carries BL2's LATENCY
 * and every other bit as it found them. */
static void test_under_tfm_the_clock_and_the_wait_states_are_left_alone(void)
{
    static const uint32_t found[] = {
        ACR_BL2,
        0x00000005u,             /* WRHIGHFREQ 0, no prefetch */
        0x00000135u,             /* WRHIGHFREQ 3 */
        0xFFFFFFDFu,             /* every other bit set, WRHIGHFREQ 1 */
        0x0000001Au,             /* another LATENCY */
    };
    uint32_t i;

    for (i = 0u; i < sizeof found / sizeof found[0]; i++) {
        model_reset(found[i]);

        tfw_cm_soc_early();
        model_flush();

        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, stray_addr, "a register other than IWDG_KR and FLASH_ACR");
        TEST_ASSERT_EQUAL_UINT32(0u, stray_calls);
        TEST_ASSERT_EQUAL_UINT32(2u, model_logged);
        TEST_ASSERT_EQUAL_HEX32(ADDR_ACR, model_log[1].addr);
        TEST_ASSERT_EQUAL_HEX32(found[i] & ACR_LATENCY, model_log[1].val & ACR_LATENCY);
        TEST_ASSERT_EQUAL_HEX32((found[i] & ~ACR_WRHIGHFREQ) | 0x20u, model_log[1].val);
    }
}

static void test_the_programming_delay_is_read_back(void)
{
    tfw_cm_soc_early();
    model_flush();

    TEST_ASSERT_EQUAL_UINT8(0u, acr_waiting);
    TEST_ASSERT_EQUAL_UINT32(ACR_POLLS, acr_reads);
    TEST_ASSERT_EQUAL_HEX32((ACR_BL2 & ~ACR_WRHIGHFREQ) | 0x20u, acr);
}

/* hal_early.h: the hook runs before .data and .bss exist. */
static void test_the_reset_mark_is_left_alone(void)
{
    tfw_cm_reset_mark = 0x12345678u;
    tfw_cm_soc_early();
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, tfw_cm_reset_mark);
    tfw_cm_reset_mark = 0u;
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_image_is_built_for_240_mhz);
    RUN_TEST(test_the_watchdog_is_petted_first);
    RUN_TEST(test_under_tfm_the_clock_and_the_wait_states_are_left_alone);
    RUN_TEST(test_the_programming_delay_is_read_back);
    RUN_TEST(test_the_reset_mark_is_left_alone);
    return UNITY_END();
}
