/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The stand-ins for a feature that is off. src/caps/pwm_none.c and tone_none.c
 * (#1712) answer sched.c, and each other's feature, for an image without PWM or
 * tone: no pin is held, and a release is OK and stops nothing.
 *
 * The no-bus stand-in, src/caps/bus_none.c (#163). A board with every bus off
 * links it where bus.c and the HAL's bus file would be, and main.c calls
 * tfw_bus_init() unconditionally. Its whole contract is that it touches
 * nothing: no I2C clock, no SPI mode, no pin, no EEPROM. Linked against the
 * mock HAL alone, so a stub that starts to bring a bus up -- bus.c's body
 * pasted back in, or one half of it -- shows in the mock's recorded state.
 * It answers the pin's other owners too: SPI holds no pin, and a driver that
 * takes the bus is told OK.
 */
#include "unity.h"
#include "hal_mock.h"
#include "bus.h"
#include "pwm.h"

#include <stdint.h>

void setUp(void) { tfw_mock_reset(); }
void tearDown(void) {}

static void assert_untouched(void)
{
    uint16_t lo = 0u, hi = 0u;

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFuL, tfw_mock_last_i2c_hz());
    TEST_ASSERT_EQUAL_HEX8(0xFFu, tfw_mock_last_i2c_addr());
    TEST_ASSERT_EQUAL_HEX8(0xFFu, tfw_mock_last_spi_mode());
    TEST_ASSERT_EQUAL_HEX8(0xFFu, tfw_mock_last_spi_clkdiv());
    TEST_ASSERT_EQUAL_HEX8(0xFFu, tfw_mock_last_spi_lsb());
    TEST_ASSERT_EQUAL_UINT(0u, tfw_mock_ow_read_count());
    TEST_ASSERT_EQUAL_size_t(0u, tfw_mock_eeprom_written(&lo, &hi));
    TEST_ASSERT_EQUAL_size_t(0u, tfw_mock_tx_pending());
    TEST_ASSERT_EQUAL_UINT(0u, tfw_mock_reset_count());
    TEST_ASSERT_EQUAL_UINT(0u, tfw_mock_watchdog_arms());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_irq_enabled());
}


/* Nothing the mock records moves: not the I2C clock bus.c's init sets first,
 * not the SPI mode, divider and bit order it sets second. Calling it again (a
 * warm restart runs main's init sequence once more) changes nothing. */
static void test_bus_none_init_twice_touches_nothing(void)
{
    tfw_bus_init();
    assert_untouched();
    tfw_bus_init();
    assert_untouched();
}

/* The HAL refuses every stop, so a release that reached it would not be OK. */
static void test_the_pwm_stand_in_holds_nothing_and_releases_ok(void)
{
    unsigned pin;

    tfw_mock_pwm_fails(TFW_ERR_TIMEOUT);
    for (pin = 0u; pin < 256u; pin++) {
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_pwm_holds((uint8_t)pin));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_pwm_release((uint8_t)pin));
    }
    assert_untouched();
}

static void test_the_tone_stand_in_holds_nothing_and_releases_ok(void)
{
    unsigned pin;

    tfw_mock_tone_stop_fails(TFW_ERR_TIMEOUT);
    for (pin = 0u; pin < 256u; pin++) {
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_tone_holds((uint8_t)pin));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_tone_release((uint8_t)pin));
    }
    assert_untouched();
}

/* The HAL refuses every setting, so a take that reached it would not be OK. */
static void test_the_bus_stand_in_holds_no_spi_pin(void)
{
    unsigned pin;

    tfw_mock_bus_init_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_bus_spi_take());
    for (pin = 0u; pin < 256u; pin++) {
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_spi_holds((uint8_t)pin));
    }
    assert_untouched();
}

static void test_the_bus_stand_in_holds_no_i2c_pin(void)
{
    unsigned pin;

    tfw_mock_bus_init_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_bus_i2c_take());
    for (pin = 0u; pin < 256u; pin++) {
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_i2c_holds((uint8_t)pin));
    }
    assert_untouched();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bus_none_init_twice_touches_nothing);
    RUN_TEST(test_the_pwm_stand_in_holds_nothing_and_releases_ok);
    RUN_TEST(test_the_tone_stand_in_holds_nothing_and_releases_ok);
    RUN_TEST(test_the_bus_stand_in_holds_no_spi_pin);
    RUN_TEST(test_the_bus_stand_in_holds_no_i2c_pin);
    return UNITY_END();
}
