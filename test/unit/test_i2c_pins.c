/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The two pins I2C keeps from its first command until reset. The suite names
 * them by the board profile's macros alone, and mk/host.mk builds it once for
 * each AVR board with I2C. It also builds it for mps2-an505 with I2C and SPI
 * on, whose profile names no pin of either bus: main() then runs the two cases
 * that board has, one for each bus.
 */

#include <string.h>
#include "unity.h"
#include "bus.h"
#include "dispatch.h"
#include "hal_mock.h"
#include "sched.h"
#include "tfw/board.h"
#include "tfw/protocol.h"
#include "tfw/config.h"

/* What the mock answers until a bus is switched on. */
#define NO_I2C_HZ   0xFFFFFFFFuL
#define NO_SPI_MODE 0xFFu

#define DEVICE 0x48u                    /* an address nothing in the build holds */
#define HOLD_MS 1000u

static const uint8_t I2C_PINS[2] = { TFW_I2C_PIN_SDA, TFW_I2C_PIN_SCL };

static uint8_t      inbuf[TFW_MAX_PAYLOAD];
static uint8_t      outbuf[TFW_MAX_PAYLOAD];
static tfw_reader_t r;
static tfw_writer_t w;

/* Each case starts from a boot: no hold and both buses off, then a mock that
 * has seen no call. */
void setUp(void)
{
    tfw_sched_init();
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

static tfw_status_t pin_mode(uint8_t pin)
{
    return run(TFW_CMD_PIN_MODE, (const uint8_t[]){ pin, (uint8_t)TFW_PIN_OUTPUT }, 2u);
}

static tfw_status_t write_pin(uint8_t pin, uint8_t level)
{
    return run(TFW_CMD_DIGITAL_WRITE, (const uint8_t[]){ pin, level }, 2u);
}

static tfw_status_t hold(uint8_t pin)
{
    return run(TFW_CMD_TIMER_SET,
               (const uint8_t[]){ pin, 1u, (uint8_t)(HOLD_MS & 0xFFu),
                                  (uint8_t)(HOLD_MS >> 8), 0u, 0u }, 6u);
}

/* Writes one byte and reads none, so the mock needs no answer to give. */
static tfw_status_t i2c_xfer(void)
{
    return run(TFW_CMD_I2C_XFER, (const uint8_t[]){ DEVICE, 0u, 0x5Au }, 3u);
}

static tfw_status_t i2c_config(uint32_t hz)
{
    return run(TFW_CMD_I2C_CONFIG,
               (const uint8_t[]){ (uint8_t)hz, (uint8_t)(hz >> 8),
                                  (uint8_t)(hz >> 16), (uint8_t)(hz >> 24) }, 4u);
}

/* Every number a host can send: SDA and SCL answer `on`, all the others 0. */
static void expect_i2c_holds(uint8_t on)
{
    unsigned pin;

    for (pin = 0u; pin < 256u; pin++) {
        uint8_t line = (uint8_t)(pin == TFW_I2C_PIN_SDA || pin == TFW_I2C_PIN_SCL);

        TEST_ASSERT_EQUAL_UINT8_MESSAGE(line ? on : 0u,
                                        tfw_bus_i2c_holds((tfw_pin_t)pin), "pin");
    }
}

static void test_sda_and_scl_are_ordinary_pins_until_the_first_i2c_command(void)
{
    uint8_t i;

    tfw_bus_init();
    TEST_ASSERT_EQUAL_UINT32(NO_I2C_HZ, tfw_mock_last_i2c_hz());
    for (i = 0u; i < 2u; i++) {
        TEST_ASSERT_EQUAL(TFW_OK, pin_mode(I2C_PINS[i]));
        TEST_ASSERT_EQUAL(TFW_OK, write_pin(I2C_PINS[i], 1u));
        TEST_ASSERT_EQUAL(TFW_OK, hold(I2C_PINS[i]));
    }
    expect_i2c_holds(0u);
}

static void test_the_first_i2c_xfer_switches_i2c_on_at_the_default_rate_and_keeps_the_pins(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, i2c_xfer());
    TEST_ASSERT_EQUAL_UINT32(TFW_I2C_DEFAULT_HZ, tfw_mock_last_i2c_hz());
    expect_i2c_holds(1u);
}

static void test_i2c_config_keeps_the_pins_at_the_rate_asked(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, i2c_config(TFW_I2C_HZ_MAX));
    TEST_ASSERT_EQUAL_UINT32(TFW_I2C_HZ_MAX, tfw_mock_last_i2c_hz());
    expect_i2c_holds(1u);

    /* A transfer after it keeps that rate, and a second I2C_CONFIG changes it. */
    TEST_ASSERT_EQUAL(TFW_OK, i2c_xfer());
    TEST_ASSERT_EQUAL_UINT32(TFW_I2C_HZ_MAX, tfw_mock_last_i2c_hz());
    TEST_ASSERT_EQUAL(TFW_OK, i2c_config(TFW_I2C_DEFAULT_HZ));
    TEST_ASSERT_EQUAL_UINT32(TFW_I2C_DEFAULT_HZ, tfw_mock_last_i2c_hz());
    expect_i2c_holds(1u);
}

static void test_a_transfer_nobody_answers_still_keeps_the_pins(void)
{
    tfw_mock_bus_fails(TFW_ERR_NACK);
    TEST_ASSERT_EQUAL(TFW_ERR_NACK, i2c_xfer());
    expect_i2c_holds(1u);
}

static void test_pin_mode_digital_write_timer_pwm_and_onewire_on_a_kept_i2c_pin_are_reserved(void)
{
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_OK, i2c_xfer());
    for (i = 0u; i < 2u; i++) {
        const uint8_t pin = I2C_PINS[i];
        const uint8_t with_one[2] = { pin, 1u };
        tfw_pinref_t  ref;

        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, pin_mode(pin));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, write_pin(pin, 1u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, hold(pin));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_PWM_WRITE, with_one, 2u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_ONEWIRE_RESET, with_one, 1u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_ONEWIRE_WRITE, with_one, 2u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_ONEWIRE_READ, with_one, 2u));

        TEST_ASSERT_EQUAL(TFW_OK, tfw_board_pin(pin, &ref));
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_pin_is_output(ref.port, ref.bit));
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_pin_level(ref.port, ref.bit));
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_holds(pin));
    }
}

static void test_digital_read_on_a_kept_i2c_pin_is_allowed(void)
{
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_OK, i2c_xfer());
    for (i = 0u; i < 2u; i++) {
        TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_DIGITAL_READ, &I2C_PINS[i], 1u));
    }
}

static void test_spi_xfer_refuses_a_kept_i2c_pin_as_chip_select_and_takes_no_spi_pin(void)
{
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_OK, i2c_xfer());
    for (i = 0u; i < 2u; i++) {
        TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION,
            run(TFW_CMD_SPI_XFER, (const uint8_t[]){ I2C_PINS[i], 0x5Au }, 2u));
    }
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_spi_holds(TFW_SPI_PIN_SCK));
    TEST_ASSERT_EQUAL_UINT8(NO_SPI_MODE, tfw_mock_last_spi_mode());
}

static void test_an_i2c_command_under_a_hold_on_sda_or_scl_is_busy_and_takes_nothing(void)
{
    uint8_t i;

    for (i = 0u; i < 2u; i++) {
        const uint8_t pin = I2C_PINS[i];
        tfw_pinref_t  ref;

        setUp();
        TEST_ASSERT_EQUAL(TFW_OK, tfw_board_pin(pin, &ref));
        TEST_ASSERT_EQUAL(TFW_OK, pin_mode(pin));
        TEST_ASSERT_EQUAL(TFW_OK, hold(pin));

        TEST_ASSERT_EQUAL(TFW_ERR_BUSY, i2c_xfer());
        TEST_ASSERT_EQUAL(TFW_ERR_BUSY, i2c_config(TFW_I2C_HZ_MAX));
        TEST_ASSERT_EQUAL_UINT32(NO_I2C_HZ, tfw_mock_last_i2c_hz());
        expect_i2c_holds(0u);

        /* The hold still ends on time, and the pins are then free to take. */
        TEST_ASSERT_EQUAL_UINT8(1u, tfw_mock_pin_level(ref.port, ref.bit));
        tfw_mock_advance(HOLD_MS);
        tfw_sched_poll();
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_pin_level(ref.port, ref.bit));
        TEST_ASSERT_EQUAL(TFW_OK, i2c_xfer());
        expect_i2c_holds(1u);
    }
}

static void expect_no_pin_taken(void)
{
    expect_i2c_holds(0u);
    TEST_ASSERT_EQUAL(TFW_OK, write_pin(TFW_I2C_PIN_SDA, 1u));
}

#define HZ(hz) { (uint8_t)(hz), (uint8_t)((hz) >> 8), \
                 (uint8_t)((hz) >> 16), (uint8_t)((hz) >> 24) }

static void test_a_refused_i2c_command_takes_no_pin(void)
{
    static const struct {
        uint8_t      cmd, len, p[4];
        tfw_status_t want;
    } REFUSED[] = {
        { TFW_CMD_I2C_XFER,   2u, { 0x80u, 0u },                 TFW_ERR_RANGE },
        { TFW_CMD_I2C_XFER,   2u, { TFW_I2C_RESERVED_ADDR, 0u }, TFW_ERR_PROTECTED_REGION },
        { TFW_CMD_I2C_XFER,   2u, { DEVICE, TFW_MAX_PAYLOAD },   TFW_ERR_RANGE },
        { TFW_CMD_I2C_XFER,   1u, { DEVICE },                    TFW_ERR_BAD_ARGC },
        { TFW_CMD_I2C_CONFIG, 3u, HZ(TFW_I2C_DEFAULT_HZ),        TFW_ERR_BAD_ARGC },
        { TFW_CMD_I2C_CONFIG, 4u, HZ(TFW_I2C_HZ_MIN - 1u),       TFW_ERR_RANGE },
        { TFW_CMD_I2C_CONFIG, 4u, HZ(TFW_I2C_HZ_MAX + 1u),       TFW_ERR_RANGE },
    };
    uint8_t i;

    for (i = 0u; i < sizeof REFUSED / sizeof REFUSED[0]; i++) {
        TEST_ASSERT_EQUAL(REFUSED[i].want,
                          run(REFUSED[i].cmd, REFUSED[i].p, REFUSED[i].len));
        expect_no_pin_taken();
    }

    /* And a rate only the HAL refuses. */
    tfw_mock_bus_init_fails(TFW_ERR_RANGE);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, i2c_config(TFW_I2C_HZ_MIN));
    expect_no_pin_taken();
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, i2c_xfer());
    expect_no_pin_taken();
}

/* 0xFF is config.h's number for a pin the board does not have, and no pin. */
static void test_a_board_that_names_no_i2c_pin_holds_none(void)
{
    unsigned pin;

    TEST_ASSERT_EQUAL_HEX8(0xFFu, TFW_I2C_PIN_SCL);
    TEST_ASSERT_EQUAL(TFW_OK, i2c_xfer());
    TEST_ASSERT_EQUAL_UINT32(TFW_I2C_DEFAULT_HZ, tfw_mock_last_i2c_hz());
    for (pin = 0u; pin < 256u; pin++) {
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(0u, tfw_bus_i2c_holds((tfw_pin_t)pin), "pin");
    }
}

static void test_a_board_that_names_no_spi_pin_holds_none(void)
{
    unsigned pin;

    TEST_ASSERT_EQUAL_HEX8(0xFFu, TFW_SPI_PIN_MOSI);
    TEST_ASSERT_EQUAL_HEX8(0xFFu, TFW_SPI_PIN_SCK);
    TEST_ASSERT_EQUAL_HEX8(0xFFu, TFW_SPI_PIN_SS);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_bus_spi_take());
    TEST_ASSERT_EQUAL_UINT8(TFW_SPI_DEFAULT_MODE, tfw_mock_last_spi_mode());
    for (pin = 0u; pin < 256u; pin++) {
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(0u, tfw_bus_spi_holds((tfw_pin_t)pin), "pin");
    }
}

int main(void)
{
    UNITY_BEGIN();
    if (TFW_I2C_PIN_SDA == 0xFFu) {
        RUN_TEST(test_a_board_that_names_no_i2c_pin_holds_none);
        RUN_TEST(test_a_board_that_names_no_spi_pin_holds_none);
        return UNITY_END();
    }
    RUN_TEST(test_sda_and_scl_are_ordinary_pins_until_the_first_i2c_command);
    RUN_TEST(test_the_first_i2c_xfer_switches_i2c_on_at_the_default_rate_and_keeps_the_pins);
    RUN_TEST(test_i2c_config_keeps_the_pins_at_the_rate_asked);
    RUN_TEST(test_a_transfer_nobody_answers_still_keeps_the_pins);
    RUN_TEST(test_pin_mode_digital_write_timer_pwm_and_onewire_on_a_kept_i2c_pin_are_reserved);
    RUN_TEST(test_digital_read_on_a_kept_i2c_pin_is_allowed);
    RUN_TEST(test_spi_xfer_refuses_a_kept_i2c_pin_as_chip_select_and_takes_no_spi_pin);
    RUN_TEST(test_an_i2c_command_under_a_hold_on_sda_or_scl_is_busy_and_takes_nothing);
    RUN_TEST(test_a_refused_i2c_command_takes_no_pin);
    return UNITY_END();
}
