/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw-boot's way out on the STM32H5 (boot/hal/cortex-m/stm32h5/boot_hide.c)
 * under the STM32H573I-DK's profile, over the register file the boot UART's
 * suite uses (test/model/cortex-m/regfile_model.c).
 *
 * ST's service is the suite's: its address goes where the part's table holds
 * it, so the call goes through the same word as on the part. A word is 32
 * bits, so mk/boot.mk links this suite at fixed addresses (-no-pie), which
 * are below 4 GiB. The stand-in records the registers as the call finds them,
 * and leaves by longjmp where the part's service starts the application. The
 * recovery stand-in leaves the same way: neither returns on the part.
 */
#include <setjmp.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "tfw/boot.h"
#include "tfw/config.h"
#include "regfile_model.h"
#include "../../../../boot_hal.h"
#include "../../../../boot_recovery.h"
#include "../../boot_soc.h"
#include "stm32h5/soc_regs.h"

/* RM0481 Rev 6: SBS_HDPLSR (14.5.2) and its values (Table 137), the table of
 * NSSLIB's functions (Table 83) and their failure value (7.7.1). Literals, so
 * that a wrong constant in soc_regs.h fails here. */
#define HDPLSR          0x44000414u
#define LEVEL_0         0xB4u
#define LEVEL_1         0x51u
#define LEVEL_2         0x8Au
#define LEVEL_3         0x6Fu
#define NSSLIB_TABLE    0x0BF9FB6Cu
#define SERVICE_REFUSED 0xF5F5F5F5u

/* The SBS answers only with its clock on: RCC_APB3ENR's SBSEN (the CMSIS
 * device header). */
#define APB3ENR       0x44020CA8u
#define APB3ENR_SBSEN 0x2u

/* The Armv8-M MPU (CMSIS core_cm33.h MPU_Type). */
#define MPU_CTRL 0xE000ED94u
#define MPU_RNR  0xE000ED98u
#define MPU_RBAR 0xE000ED9Cu
#define MPU_RLAR 0xE000EDA0u
#define MPU_MAIR0 0xE000EDC0u

enum { STARTED = 1, REFUSED = 2 };
static jmp_buf out;

static int      service_raises;
static unsigned service_calls;
static uint32_t service_vt;
static uint32_t service_region;
static uint32_t seen_level, seen_ctrl, seen_rnr, seen_rbar, seen_rlar;
static unsigned seen_uart_on;

static unsigned     uart_on;
static uint8_t      handoff[TFW_BOOT_HANDOFF_LEN];
static tfw_status_t refused_for;

static uint32_t service(uint32_t vector_table, uint32_t region)
{
    service_calls++;
    service_vt     = vector_table;
    service_region = region;
    seen_level     = regfile_model_peek(HDPLSR);
    seen_ctrl      = regfile_model_peek(MPU_CTRL);
    seen_rnr       = regfile_model_peek(MPU_RNR);
    seen_rbar      = regfile_model_peek(MPU_RBAR);
    seen_rlar      = regfile_model_peek(MPU_RLAR);
    seen_uart_on   = uart_on;
    if (!service_raises) {
        return SERVICE_REFUSED;
    }
    regfile_model_poke(HDPLSR, LEVEL_2);
    longjmp(out, STARTED);
}

void tfw_cm_boot_uart_off(void)
{
    uart_on = 0u;
}

void tfw_boot_uart_init(uint32_t baud)
{
    TEST_ASSERT_EQUAL_UINT32(TFW_UART_BAUD, baud);
    uart_on = 1u;
}

void tfw_boot_handoff_write(const uint8_t *block, uint8_t len)
{
    TEST_ASSERT_TRUE(len <= sizeof handoff);
    memcpy(handoff, block, len);
}

_Noreturn void tfw_boot_recovery(tfw_boot_platform_t *plat, tfw_status_t reason)
{
    TEST_ASSERT_NOT_NULL(plat);
    refused_for = reason;
    longjmp(out, REFUSED);
}

/* Leaves tfw-boot with the part at `level`, and says which way it went. */
static int leave_at(uint32_t level)
{
    int way;

    regfile_model_poke(HDPLSR, level);
    way = setjmp(out);
    if (way == 0) {
        tfw_boot_jump_application();
        TEST_FAIL_MESSAGE("the hand-off returned");
    }
    return way;
}

void setUp(void)
{
    uintptr_t at = (uintptr_t)&service;

    regfile_model_reset();
    TEST_ASSERT_TRUE_MESSAGE(at <= UINT32_MAX, "the suite is not linked at fixed addresses");
    regfile_model_poke(NSSLIB_TABLE, (uint32_t)at);
    service_raises = 1;
    service_calls  = 0u;
    service_vt     = 0u;
    service_region = UINT32_MAX;
    seen_level = seen_ctrl = seen_rnr = seen_rbar = seen_rlar = 0u;
    seen_uart_on = 1u;
    uart_on      = 1u;
    refused_for  = TFW_OK;
    memset(handoff, 0xA5, sizeof handoff);   /* what boot_main.c left there */
}

void tearDown(void)
{
}

/* The one way to the application is the service, called once, at level 1,
 * with the application's vector table. The UART is back at reset by then, and
 * the block for the application is as boot_main.c wrote it. */
static void test_the_hide_level_rises_before_the_application_starts(void)
{
    uint8_t written[sizeof handoff];

    memcpy(written, handoff, sizeof written);
    TEST_ASSERT_EQUAL_INT(STARTED, leave_at(LEVEL_1));
    TEST_ASSERT_EQUAL_UINT(1u, service_calls);
    TEST_ASSERT_EQUAL_HEX32(TFW_APP_REGION_BASE, service_vt);
    TEST_ASSERT_EQUAL_HEX32(LEVEL_1, seen_level);
    TEST_ASSERT_EQUAL_HEX32(LEVEL_2, regfile_model_peek(HDPLSR));
    TEST_ASSERT_BITS_HIGH(APB3ENR_SBSEN, regfile_model_peek(APB3ENR));
    TEST_ASSERT_EQUAL_UINT(0u, seen_uart_on);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(written, handoff, sizeof handoff);
}

/* What every refusal leaves: recovery with the UART on to say so, no MPU,
 * and nothing of the block that held the CDI. */
static void assert_refused(int way)
{
    static const uint8_t none[sizeof handoff];

    TEST_ASSERT_EQUAL_INT(REFUSED, way);
    TEST_ASSERT_EQUAL_INT(TFW_ERR_BAD_STATE, refused_for);
    TEST_ASSERT_EQUAL_UINT(1u, uart_on);
    TEST_ASSERT_EQUAL_HEX32(0u, regfile_model_peek(MPU_CTRL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(none, handoff, sizeof handoff);
}

/* The service that returns has refused. A level other than 1 is refused
 * before the service is called at all. */
static void test_a_level_that_does_not_rise_starts_no_application(void)
{
    static const uint32_t others[] = { LEVEL_0, LEVEL_2, LEVEL_3, 0u };
    unsigned i;

    service_raises = 0;
    assert_refused(leave_at(LEVEL_1));
    TEST_ASSERT_EQUAL_UINT(1u, service_calls);

    for (i = 0u; i < sizeof others / sizeof others[0]; i++) {
        setUp();
        assert_refused(leave_at(others[i]));
        TEST_ASSERT_EQUAL_UINT(0u, service_calls);
    }
}

/* The region the service enables is the one it is told, still disabled at the
 * call, and spans the application's region exactly: the reset handler is in
 * it wherever the linker put it, and tfw-boot and the platform block are
 * not. Executable, and read-only at either privilege. */
static void test_the_region_handed_over_covers_the_applications_reset_handler(void)
{
    TEST_ASSERT_EQUAL_INT(STARTED, leave_at(LEVEL_1));
    TEST_ASSERT_EQUAL_UINT32(seen_rnr, service_region);
    TEST_ASSERT_EQUAL_HEX32(TFW_APP_REGION_BASE, seen_rbar & ~0x1Fu);
    TEST_ASSERT_EQUAL_HEX32(TFW_APP_REGION_BASE + TFW_APP_REGION_SIZE - 1u, seen_rlar | 0x1Fu);
    TEST_ASSERT_EQUAL_HEX32(0u, seen_rlar & 0x1u);          /* EN */
    TEST_ASSERT_EQUAL_HEX32(0u, seen_rbar & 0x1u);          /* XN */
    TEST_ASSERT_EQUAL_HEX32(0x3u, (seen_rbar >> 1) & 0x3u); /* AP */
    /* Its attribute, number 0, is normal memory; 0 there would be Device. */
    TEST_ASSERT_EQUAL_HEX32(0u, (seen_rlar >> 1) & 0x7u);
    TEST_ASSERT_EQUAL_HEX32(0xAAu, regfile_model_peek(MPU_MAIR0) & 0xFFu);
    /* ENABLE and PRIVDEFENA: everything outside the region stays mapped. */
    TEST_ASSERT_EQUAL_HEX32(0x5u, seen_ctrl);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_hide_level_rises_before_the_application_starts);
    RUN_TEST(test_a_level_that_does_not_rise_starts_no_application);
    RUN_TEST(test_the_region_handed_over_covers_the_applications_reset_handler);
    return UNITY_END();
}
