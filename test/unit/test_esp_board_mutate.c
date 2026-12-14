/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Seeded mutation test for the ESP32 board bring-up, src/hal/esp32/hal_board.c,
 * built as the PoE board builds it: TFW_ESP_COPROC_EN_GPIO names the
 * co-processor's enable line, here GPIO 54 so that a mask built in 32 bits is
 * seen. Over a stand-in gpio driver (test/mock/esp32/board/) it holds that the
 * line is driven low before it is made an output, configured as a pulled-down
 * output with no interrupt, driven low again and held; and that any of those
 * calls failing stops the bring-up there with TFW_ERR_INTERNAL and logs one
 * error line naming the enable GPIO.
 * test_esp_board_nocoproc_mutate.c holds the build without one.
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "driver/gpio.h"
#include "hal_esp32.h"

enum { E_SET = 1, E_CONFIG, E_HOLD };

static int           ops[8];
static long          args[8][2];
static unsigned      nops;
static unsigned      fail_at;   /* 1-based call to fail; 0 none */
static gpio_config_t cfg_seen;
static unsigned      logs;
static char          log_level, log_tag[16], log_line[96];

/* The esp_log.h stand-in (test/mock/esp32/esp_log.h): counts and keeps the last line. */
void mock_esp_log(char level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    logs++;
    log_level = level;
    snprintf(log_tag, sizeof log_tag, "%s", tag);
    va_start(ap, fmt);
    vsnprintf(log_line, sizeof log_line, fmt, ap);
    va_end(ap);
}

static esp_err_t log_call(int op, long a, long b)
{
    TEST_ASSERT_LESS_THAN_UINT(8u, nops);
    ops[nops]     = op;
    args[nops][0] = a;
    args[nops][1] = b;
    nops++;
    return nops == fail_at ? ESP_FAIL : ESP_OK;
}

esp_err_t gpio_config(const gpio_config_t *pGPIOConfig)
{
    cfg_seen = *pGPIOConfig;
    return log_call(E_CONFIG, 0, 0);
}

esp_err_t gpio_set_level(gpio_num_t gpio_num, uint32_t level)
{
    return log_call(E_SET, gpio_num, (long)level);
}

esp_err_t gpio_hold_en(gpio_num_t gpio_num)
{
    return log_call(E_HOLD, gpio_num, 0);
}

void setUp(void)
{
    nops    = 0u;
    fail_at = 0u;
    logs        = 0u;
    log_level   = 0;
    log_tag[0]  = '\0';
    log_line[0] = '\0';
    cfg_seen.pin_bit_mask = 0u;
    cfg_seen.mode         = GPIO_MODE_DISABLE;
    cfg_seen.pull_up_en   = GPIO_PULLUP_ENABLE;
    cfg_seen.pull_down_en = GPIO_PULLDOWN_DISABLE;
    cfg_seen.intr_type    = GPIO_INTR_ANYEDGE;
}

void tearDown(void) {}

static void assert_call(unsigned i, int op, long a, long b)
{
    TEST_ASSERT_EQUAL_INT(op, ops[i]);
    TEST_ASSERT_EQUAL_INT(a, args[i][0]);
    TEST_ASSERT_EQUAL_INT(b, args[i][1]);
}

static void test_the_coprocessor_is_driven_low_configured_and_held(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_esp_board_init());
    TEST_ASSERT_EQUAL_UINT(4u, nops);
    assert_call(0u, E_SET, 54, 0);
    assert_call(1u, E_CONFIG, 0, 0);
    assert_call(2u, E_SET, 54, 0);
    assert_call(3u, E_HOLD, 54, 0);
    TEST_ASSERT_EQUAL_HEX64(1ULL << 54, cfg_seen.pin_bit_mask);
    TEST_ASSERT_EQUAL(GPIO_MODE_OUTPUT, cfg_seen.mode);
    TEST_ASSERT_EQUAL(GPIO_PULLUP_DISABLE, cfg_seen.pull_up_en);
    TEST_ASSERT_EQUAL(GPIO_PULLDOWN_ENABLE, cfg_seen.pull_down_en);
    TEST_ASSERT_EQUAL(GPIO_INTR_DISABLE, cfg_seen.intr_type);
}

static void test_a_failed_call_stops_the_bring_up(void)
{
    unsigned i;

    for (i = 1u; i <= 4u; i++) {
        setUp();
        fail_at = i;
        TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, tfw_esp_board_init());
        TEST_ASSERT_EQUAL_UINT(i, nops);
    }
}

/* main() drops the status, so each refusal must leave one error line naming GPIO54. */
static void test_a_failed_call_says_the_coprocessor_is_not_held(void)
{
    unsigned i;

    for (i = 1u; i <= 4u; i++) {
        setUp();
        fail_at = i;
        TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, tfw_esp_board_init());
        TEST_ASSERT_EQUAL_UINT(1u, logs);
        TEST_ASSERT_EQUAL_CHAR('E', log_level);
        TEST_ASSERT_EQUAL_STRING("tfw-board", log_tag);
        TEST_ASSERT_NOT_NULL(strstr(log_line, "GPIO54"));
    }
}

/* A held enable is the normal boot and says nothing. */
static void test_a_held_coprocessor_logs_nothing(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_esp_board_init());
    TEST_ASSERT_EQUAL_UINT(0u, logs);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_coprocessor_is_driven_low_configured_and_held);
    RUN_TEST(test_a_failed_call_stops_the_bring_up);
    RUN_TEST(test_a_failed_call_says_the_coprocessor_is_not_held);
    RUN_TEST(test_a_held_coprocessor_logs_nothing);
    return UNITY_END();
}
