/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32 pin HALs on the host (#163), linked together against the gpio,
 * LEDC and oneshot ADC drivers in test/mock/esp_pins_mock.c. Each HAL's
 * branches are pinned by its own test_esp_*_mutate.c; what stays here is
 * what none of those asserts: the board's last ADC channel is ADC_CHANNEL_7,
 * and a PWM timer past the record is configured on every write.
 */
#include "unity.h"
#include "tfw/hal.h"
#include "tfw/config.h"
#include "esp_pins_mock.h"

void setUp(void)
{
    (void)tfw_hal_adc_set_ref(TFW_ADC_REF_VCC);
    mock_pins_reset();
}

void tearDown(void)
{
}

/* --- hal_adc.c -------------------------------------------------------- */

static void test_the_last_adc_channel_is_read(void)
{
    uint16_t raw = 0u;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_adc_read((uint8_t)(TFW_ADC_COUNT - 1u), &raw));
    TEST_ASSERT_EQUAL_INT(ADC_CHANNEL_7, mock_pins.read_channel);
}

/* --- hal_pwm.c -------------------------------------------------------- */

/* A timer past the record (LEDC_TIMER_MAX) on a known speed mode is never
 * marked up, so each write hands it to ledc_timer_config again, as
 * test_esp_pwm_mutate.c pins for a speed mode past the record. */
static void test_a_timer_outside_the_record_is_configured_every_write(void)
{
    const tfw_pwmref_t p = { 1u, 5u, (uint8_t)LEDC_TIMER_MAX, (uint8_t)LEDC_LOW_SPEED_MODE };
    unsigned w;

    for (w = 0u; w < 2u; w++) {
        mock_pins_reset();
        TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_pwm_write(&p, 9u));
        TEST_ASSERT_EQUAL_UINT(1u, mock_pins.timer_configs);
        TEST_ASSERT_EQUAL_UINT(1u, mock_pins.channel_configs);
        TEST_ASSERT_EQUAL(LEDC_TIMER_MAX, mock_pins.timer.timer_num);
        TEST_ASSERT_EQUAL(LEDC_LOW_SPEED_MODE, mock_pins.timer.speed_mode);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_last_adc_channel_is_read);
    RUN_TEST(test_a_timer_outside_the_record_is_configured_every_write);
    return UNITY_END();
}
