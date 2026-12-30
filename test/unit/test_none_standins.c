/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The none stand-ins' no-op entry points: each is called, and what a caller
 * can see of the stand-in is asserted after it.
 *
 * The trial's stand-ins answer nothing, so what shows is what they leave
 * alone. ota_trial.c's own callees are defined here, for a device on an
 * overdue trial whose application refuses it: ota_trial.c linked in the
 * stand-in's place would arm the watchdog, ask the application and reset.
 */

#include <stdint.h>
#include "unity.h"
#include "tfw/config.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "app_runner.h"
#include "ota_trial.h"
#include "auth_session.h"
#include "update_request.h"

static unsigned trial_reads, arms, pets, resets, app_asks;
static tfw_ms_t now;

uint8_t tfw_ota_trial_on(void)
{
    trial_reads++;
    return 1u;
}

void tfw_hal_watchdog_arm(void) { arms++; }
void tfw_hal_watchdog_pet(void) { pets++; }
void tfw_hal_reset(void)        { resets++; }

/* Each reading is a whole trial after the last. */
tfw_ms_t tfw_hal_millis(void)
{
    now += (tfw_ms_t)TFW_OTA_TRIAL_TIMEOUT_S * 1000u;
    return now;
}

tfw_app_state_t tfw_app_runner_state(void)
{
    app_asks++;
    return TFW_APP_STATE_FAILED;
}

tfw_status_t tfw_app_runner_after_update(void)
{
    app_asks++;
    return TFW_ERR_BAD_STATE;
}

void setUp(void)
{
    trial_reads = arms = pets = resets = app_asks = 0u;
    now = 0u;
}

void tearDown(void) {}

static void test_ota_trial_start_returns(void)
{
    tfw_ota_trial_start();
    TEST_ASSERT_EQUAL_UINT(0u, trial_reads);
    TEST_ASSERT_EQUAL_UINT(0u, arms);
    TEST_ASSERT_EQUAL_UINT32(0u, now);
}

static void test_ota_trial_after_init_returns(void)
{
    tfw_ota_trial_start();
    tfw_ota_trial_after_init();
    TEST_ASSERT_EQUAL_UINT(0u, app_asks);
    TEST_ASSERT_EQUAL_UINT(0u, resets);
}

static void test_ota_trial_poll_is_safe_to_call_twice(void)
{
    tfw_ota_trial_start();
    tfw_ota_trial_poll();
    tfw_ota_trial_poll();
    TEST_ASSERT_EQUAL_UINT(0u, pets);
    TEST_ASSERT_EQUAL_UINT(0u, resets);
}

static void test_auth_session_init_leaves_gate_ok(void)
{
    tfw_auth_session_init();
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_auth_gate());
}

static void test_update_request_arm_leaves_unsupported(void)
{
    tfw_update_request_arm();
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_update_request_supported());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_update_request_session());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ota_trial_start_returns);
    RUN_TEST(test_ota_trial_after_init_returns);
    RUN_TEST(test_ota_trial_poll_is_safe_to_call_twice);
    RUN_TEST(test_auth_session_init_leaves_gate_ok);
    RUN_TEST(test_update_request_arm_leaves_unsupported);
    return UNITY_END();
}
