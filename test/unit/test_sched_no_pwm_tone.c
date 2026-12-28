/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The pin scheduler as an image without PWM or tone links it: sched.c beside
 * pwm_none.c and tone_none.c (#1712), the ATtiny85's set. The handlers are
 * called directly, because the dispatcher would bring the real ones in.
 */
#include "unity.h"
#include "sched.h"
#include "hal_mock.h"
#include "tfw/board.h"
#include "board_profile.h"

/* D9, PORTB bit 1: a pin with a compare unit, which the stand-ins ignore. */
#define PIN     9u
#define PIN_BIT 1u

void setUp(void)
{
    tfw_mock_reset();
    tfw_sched_init();
}
void tearDown(void) {}

static uint8_t level_now(void) { return tfw_mock_pin_level(TFW_ADDR_PINB, PIN_BIT); }

/* Every stop is refused by the HAL, so a hold that reached one would fail. */
static void test_a_hold_arms_and_reverts_with_the_stand_ins_linked(void)
{
    uint8_t      in[6] = { PIN, 1u, 100u, 0u, 0u, 0u };
    uint8_t      out[1];
    tfw_reader_t r;
    tfw_writer_t w;

    tfw_mock_pwm_fails(TFW_ERR_TIMEOUT);
    tfw_mock_tone_stop_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_holds(PIN));

    tfw_reader_init(&r, in, (uint8_t)sizeof in);
    tfw_writer_init(&w, out, (uint8_t)sizeof out);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_sched_cmd_set(&r, &w));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_holds(PIN));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_holds(PIN + 1u));

    tfw_mock_advance(99u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    tfw_mock_advance(1u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_holds(PIN));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_hold_arms_and_reverts_with_the_stand_ins_linked);
    return UNITY_END();
}
