/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * TONE on the two pins I2C keeps. A suite of its own, because the ATmega32U4,
 * which test_i2c_pins.c is also built for, has no tone. It names the pins by
 * the board profile's macros alone, and mk/host.mk builds it for the ATmega328P
 * and the ATmega2560.
 */

#include <string.h>
#include "unity.h"
#include "bus.h"
#include "dispatch.h"
#include "hal_mock.h"
#include "pwm.h"
#include "tfw/board.h"
#include "tfw/protocol.h"
#include "tfw/config.h"

#define TONE_HZ 1000u

static const uint8_t I2C_PINS[2] = { TFW_I2C_PIN_SDA, TFW_I2C_PIN_SCL };

static uint8_t      inbuf[TFW_MAX_PAYLOAD];
static uint8_t      outbuf[TFW_MAX_PAYLOAD];
static tfw_reader_t r;
static tfw_writer_t w;

/* From a boot: both buses off, then a mock that has seen no call. */
void setUp(void)
{
    tfw_bus_init();
    tfw_mock_reset();
}
void tearDown(void) {}

static tfw_status_t run(uint8_t cmd, const uint8_t *p, uint8_t n)
{
    memcpy(inbuf, p, n);
    tfw_reader_init(&r, inbuf, n);
    tfw_writer_init(&w, outbuf, (uint8_t)sizeof outbuf);
    return tfw_dispatch(cmd, &r, &w);
}

/* A tone on `pin` answers `want`, and nothing sounds. */
static void expect_no_tone(uint8_t pin, tfw_status_t want)
{
    TEST_ASSERT_EQUAL(want, run(TFW_CMD_TONE,
        (const uint8_t[]){ pin, (uint8_t)(TONE_HZ & 0xFFu), (uint8_t)(TONE_HZ >> 8) }, 3u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_tone_holds(pin));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_tone_holds(TFW_TONE_PIN));
    TEST_ASSERT_EQUAL_UINT16(0u, tfw_mock_tone_hz());
}

static void test_tone_on_a_kept_i2c_pin_is_reserved(void)
{
    const uint32_t hz = TFW_I2C_DEFAULT_HZ;
    uint8_t        i;

    /* Until I2C is on they are ordinary pins, and neither is the tone pin. */
    for (i = 0u; i < 2u; i++) {
        expect_no_tone(I2C_PINS[i], TFW_ERR_UNSUPPORTED);
    }
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_I2C_CONFIG,
        (const uint8_t[]){ (uint8_t)hz, (uint8_t)(hz >> 8),
                           (uint8_t)(hz >> 16), (uint8_t)(hz >> 24) }, 4u));
    for (i = 0u; i < 2u; i++) {
        expect_no_tone(I2C_PINS[i], TFW_ERR_RESERVED_PIN);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_tone_on_a_kept_i2c_pin_is_reserved);
    return UNITY_END();
}
