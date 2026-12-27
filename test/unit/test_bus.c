/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * I2C, SPI and 1-Wire -- and the carve-out that keeps the secure element from
 * being reachable as an ordinary peripheral.
 */

#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "unity.h"
#include "bus.h"
#include "dispatch.h"
#include "hal_mock.h"
#include "ota_store.h"
#include "w5x00.h"
#include "tfw/board.h"
#include "tfw/protocol.h"
#include "tfw/config.h"

static uint8_t     inbuf[TFW_MAX_PAYLOAD];
static uint8_t     outbuf[TFW_MAX_PAYLOAD];
static tfw_reader_t r;
static tfw_writer_t w;

/* The bus as test_an_spi_transfer_is_full_duplex sees it: hal_mock.c's weak
 * tfw_hal_spi_xfer, which drops the bytes written, with every call and the
 * bytes it clocks out recorded first. */
static uint8_t spi_calls;
static uint8_t spi_len;
static uint8_t spi_wr[8];

tfw_status_t tfw_hal_spi_xfer(const tfw_pinref_t *cs, const uint8_t *wr,
                              uint8_t *rd, uint8_t len)
{
    spi_calls++;
    spi_len = len;
    memcpy(spi_wr, wr, len < sizeof spi_wr ? len : sizeof spi_wr);
    return tfw_mock_spi_xfer(cs, wr, rd, len);
}

void setUp(void)
{
    tfw_mock_reset();
    spi_calls = 0u;
    spi_len = 0u;
    memset(spi_wr, 0, sizeof spi_wr);
}
void tearDown(void) {}

static tfw_status_t run(uint8_t cmd, const uint8_t *p, uint8_t n)
{
    if (n) { memcpy(inbuf, p, n); }
    tfw_reader_init(&r, inbuf, n);
    tfw_writer_init(&w, outbuf, (uint8_t)sizeof outbuf);
    return tfw_dispatch(cmd, &r, &w);
}

static void test_an_i2c_transfer_reaches_the_addressed_device(void)
{
    const uint8_t resp[3] = { 0xAA, 0xBB, 0xCC };
    tfw_mock_set_bus_response(resp, 3u);

    /* addr 0x48, read 3, write one register byte */
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x48u, 3u, 0x00u }, 3u));
    TEST_ASSERT_EQUAL_UINT8(0x48u, tfw_mock_last_i2c_addr());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(resp, outbuf, 3u);
}

/*
 * THE CARVE-OUT.
 *
 * The ATECC608 sits on the same I2C bus. A generic transfer that could address
 * it would let a host talk to the element around the firmware's crypto layer --
 * reading its configuration, exhausting its monotonic counters, or issuing
 * commands the attestation path assumes only it issues. The device's own root
 * of trust would become an ordinary peripheral.
 */
static void test_the_secure_elements_address_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION,
        run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x60u, 1u, 0x00u }, 3u));
    /* and the transfer never happened */
    TEST_ASSERT_NOT_EQUAL(0x60u, tfw_mock_last_i2c_addr());
}

/* Refused whether or not an element is fitted. A build that allowed it when
 * absent would allow it the moment one was added. */
static void test_the_reserved_address_is_refused_even_with_no_element_present(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION,
        run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x60u, 0u, 0x01u }, 3u));
    TEST_ASSERT_NOT_EQUAL(0x60u, tfw_mock_last_i2c_addr());
}

/* The ATECC608C-TFLXTLS on the MIKROE-6774 Click answers at 0x36 as shipped
 * (DS40002515B section 3.1). The board profile says so, and the carve-out
 * follows it -- and keeps 0x60 too, because hosts were told about that one. */
static void test_the_click_boards_element_address_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION,
        run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x36u, 1u, 0x00u }, 3u));
    TEST_ASSERT_NOT_EQUAL(0x36u, tfw_mock_last_i2c_addr());
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION,
        run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x36u, 0u, 0x01u }, 3u));
    TEST_ASSERT_NOT_EQUAL(0x36u, tfw_mock_last_i2c_addr());
}

/* This build links bus_held_none.c, not the OPTIGA transport: its address is
 * an ordinary device's (test_bus_optiga.c is the build that refuses it). */
static void test_the_optiga_address_reaches_the_bus_without_its_transport(void)
{
    const uint8_t resp[1] = { 0x5Au };
    tfw_mock_set_bus_response(resp, 1u);

    TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_i2c_held(0x30u));
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x30u, 1u, 0x00u }, 3u));
    TEST_ASSERT_EQUAL_UINT8(0x30u, tfw_mock_last_i2c_addr());
    TEST_ASSERT_EQUAL_HEX8(0x5Au, outbuf[0]);
}

static void test_an_address_beyond_seven_bits_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
        run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0xFFu, 1u, 0x00u }, 3u));
}

static void test_a_read_longer_than_a_reply_can_carry_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
        run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x48u, 200u, 0x00u }, 3u));
}

/* The bounds are inclusive: 0x7F is a seven-bit address, and a transfer of
 * exactly TFW_MAX_PAYLOAD - 1 bytes is the largest a reply can carry, so each
 * bus accepts it. */
static void test_the_highest_seven_bit_address_reaches_the_bus(void)
{
    const uint8_t resp[1] = { 0x5Au };
    tfw_mock_set_bus_response(resp, 1u);

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x7Fu, 1u, 0x00u }, 3u));
    TEST_ASSERT_EQUAL_UINT8(0x7Fu, tfw_mock_last_i2c_addr());
}

static void test_a_transfer_of_the_largest_reply_is_accepted_on_every_bus(void)
{
    const uint8_t max = (uint8_t)(TFW_MAX_PAYLOAD - 1u);
    uint8_t       resp[TFW_MAX_PAYLOAD - 1u];
    uint8_t       req[TFW_MAX_PAYLOAD];

    for (uint8_t i = 0u; i < max; i++) { resp[i] = (uint8_t)(0x80u + i); }
    tfw_mock_set_bus_response(resp, max);

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_I2C_XFER, (const uint8_t[]){ 0x48u, max, 0x00u }, 3u));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(resp, outbuf, max);

    memset(req, 0xA5, sizeof req);
    req[0] = 10u;                                   /* SPI chip-select */
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_SPI_XFER, req, (uint8_t)(1u + max)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(resp, outbuf, max);

    req[0] = 9u;                                    /* 1-Wire pin */
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_ONEWIRE_WRITE, req, (uint8_t)(1u + max)));
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_ONEWIRE_READ, (const uint8_t[]){ 9u, max }, 2u));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(resp, outbuf, max);
}

static void test_an_spi_transfer_returns_the_bytes_clocked_in(void)
{
    const uint8_t resp[2] = { 0x12, 0x34 };
    tfw_mock_set_bus_response(resp, 2u);

    /* cs on pin 10, two bytes out */
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_SPI_XFER, (const uint8_t[]){ 10u, 0xAAu, 0xBBu }, 3u));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(resp, outbuf, 2u);
}

/* Full duplex: the bytes out and the bytes in share one transfer, on the same
 * clocks: a single bus call of the write's length that carries the bytes
 * written and answers the bytes read. */
static void test_an_spi_transfer_is_full_duplex(void)
{
    const uint8_t out[3] = { 0xAAu, 0xBBu, 0xCCu };
    const uint8_t resp[3] = { 0x12u, 0x34u, 0x56u };
    tfw_mock_set_bus_response(resp, 3u);

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_SPI_XFER, (const uint8_t[]){ 10u, 0xAAu, 0xBBu, 0xCCu }, 4u));
    TEST_ASSERT_EQUAL_UINT8(1u, spi_calls);
    TEST_ASSERT_EQUAL_UINT8(3u, spi_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(out, spi_wr, 3u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(resp, outbuf, 3u);
}

/* A reserved chip-select -- a TPM's, or the UART's pins -- is refused for the
 * same reason the element's address is. */
static void test_a_reserved_chip_select_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION,
        run(TFW_CMD_SPI_XFER, (const uint8_t[]){ 1u, 0xAAu }, 2u));
}

static void test_a_onewire_reset_reports_presence(void)
{
    tfw_mock_ow_presence_set(1u);
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_ONEWIRE_RESET, (const uint8_t[]){ 9u }, 1u));
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[0]);

    tfw_mock_ow_presence_set(0u);
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_ONEWIRE_RESET, (const uint8_t[]){ 9u }, 1u));
    TEST_ASSERT_EQUAL_UINT8(0u, outbuf[0]);
}

/* A DS18B20 exchange, as the host would drive it: reset, write a command,
 * read the scratchpad. No part of that sequence is in the firmware. */
static void test_a_onewire_sensor_exchange_needs_no_sensor_code_in_firmware(void)
{
    const uint8_t scratchpad[2] = { 0x50, 0x05 };   /* +85.0 C, the power-on value */
    tfw_mock_ow_presence_set(1u);
    tfw_mock_set_bus_response(scratchpad, 2u);

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_ONEWIRE_RESET, (const uint8_t[]){ 9u }, 1u));
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_ONEWIRE_WRITE, (const uint8_t[]){ 9u, 0xCCu, 0xBEu }, 3u));
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_ONEWIRE_READ,  (const uint8_t[]){ 9u, 2u }, 2u));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(scratchpad, outbuf, 2u);
}

static void test_onewire_on_a_reserved_pin_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_ONEWIRE_RESET, (const uint8_t[]){ 1u }, 1u));
}

/* Read refuses the pins reset and write refuse, before any read slot. */
static void test_a_onewire_read_on_a_reserved_or_in_use_pin_is_refused(void)
{
    unsigned pin;
    unsigned refused = 0u;
    unsigned in_use  = 0u;

    for (pin = 0u; pin < 256u; pin++) {
        const uint8_t flags = tfw_board_pin_flags((tfw_pin_t)pin);

        if (!(flags & (TFW_PIN_RESERVED | TFW_PIN_IN_USE))) {
            continue;
        }
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN,
            run(TFW_CMD_ONEWIRE_READ, (const uint8_t[]){ (uint8_t)pin, 2u }, 2u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN,
            run(TFW_CMD_ONEWIRE_WRITE, (const uint8_t[]){ (uint8_t)pin, 0xCCu }, 2u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN,
            run(TFW_CMD_ONEWIRE_RESET, (const uint8_t[]){ (uint8_t)pin }, 1u));
        refused++;
        in_use += (flags & TFW_PIN_IN_USE) ? 1u : 0u;
    }
    TEST_ASSERT_TRUE(in_use > 0u);   /* the UART's pins, on every board */
    TEST_ASSERT_TRUE(refused >= in_use);
    TEST_ASSERT_EQUAL_UINT(0u, tfw_mock_ow_read_count());
}

static void test_a_zero_length_bus_transfer_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, run(TFW_CMD_ONEWIRE_READ, (const uint8_t[]){ 9u, 0u }, 2u));
}

/* I2C_CONFIG: a sensible clock reaches tfw_hal_i2c_init(), and one outside the
 * interval the wire accepts is refused before it does. */
static void test_i2c_config_applies_a_clock_within_range(void)
{
    /* 400 kHz, little-endian: 0x00061A80 */
    TEST_ASSERT_EQUAL(TFW_OK,
        run(TFW_CMD_I2C_CONFIG, (const uint8_t[]){ 0x80u, 0x1Au, 0x06u, 0x00u }, 4u));
    TEST_ASSERT_EQUAL_UINT32(400000uL, tfw_mock_last_i2c_hz());
}

static void test_i2c_config_refuses_a_clock_below_the_floor(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
        run(TFW_CMD_I2C_CONFIG, (const uint8_t[]){ 0u, 0u, 0u, 0u }, 4u));
    /* and the HAL never saw it -- the mock's reset value is out of range for
     * any real call, so this is not confused with a genuine zero request. */
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFuL, tfw_mock_last_i2c_hz());
}

static void test_i2c_config_refuses_a_clock_above_the_ceiling(void)
{
    /* 2 MHz: 0x001E8480, past TFW_I2C_HZ_MAX (400 kHz) */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
        run(TFW_CMD_I2C_CONFIG, (const uint8_t[]){ 0x80u, 0x84u, 0x1Eu, 0x00u }, 4u));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFuL, tfw_mock_last_i2c_hz());
}

static void test_i2c_config_rejects_the_wrong_argument_count(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC,
        run(TFW_CMD_I2C_CONFIG, (const uint8_t[]){ 0x80u, 0x1Au, 0x06u }, 3u));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFuL, tfw_mock_last_i2c_hz());
}

/* SPI_CONFIG: mode, clkdiv and bit order all reach tfw_hal_spi_init() intact,
 * and each of the three is bounded independently. */
static void test_spi_config_applies_mode_clkdiv_and_bit_order(void)
{
    TEST_ASSERT_EQUAL(TFW_OK,
        run(TFW_CMD_SPI_CONFIG, (const uint8_t[]){ 3u, 2u, 1u }, 3u));
    TEST_ASSERT_EQUAL_UINT8(3u, tfw_mock_last_spi_mode());
    TEST_ASSERT_EQUAL_UINT8(2u, tfw_mock_last_spi_clkdiv());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_mock_last_spi_lsb());
}

static void test_spi_config_refuses_a_mode_past_three(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
        run(TFW_CMD_SPI_CONFIG, (const uint8_t[]){ 4u, 0u, 0u }, 3u));
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_mock_last_spi_mode());
}

static void test_spi_config_refuses_a_clkdiv_past_three(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
        run(TFW_CMD_SPI_CONFIG, (const uint8_t[]){ 0u, 4u, 0u }, 3u));
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_mock_last_spi_mode());
}

static void test_spi_config_refuses_a_bit_order_past_one(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
        run(TFW_CMD_SPI_CONFIG, (const uint8_t[]){ 0u, 0u, 2u }, 3u));
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_mock_last_spi_mode());
}

static void test_spi_config_rejects_the_wrong_argument_count(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC,
        run(TFW_CMD_SPI_CONFIG, (const uint8_t[]){ 0u, 0u }, 2u));
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_mock_last_spi_mode());
}

/* The I2C default alone: SPI keeps the setting it has. */
static void test_bus_init_applies_the_config_defaults(void)
{
    TEST_ASSERT_EQUAL(TFW_OK,
        run(TFW_CMD_I2C_CONFIG, (const uint8_t[]){ 0x80u, 0x1Au, 0x06u, 0x00u }, 4u));
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_SPI_CONFIG, (const uint8_t[]){ 3u, 2u, 1u }, 3u));
    TEST_ASSERT_EQUAL_UINT32(400000uL, tfw_mock_last_i2c_hz());
    tfw_bus_init();
    TEST_ASSERT_EQUAL_UINT32(TFW_I2C_DEFAULT_HZ, tfw_mock_last_i2c_hz());
    TEST_ASSERT_EQUAL_UINT8(3u, tfw_mock_last_spi_mode());
    TEST_ASSERT_EQUAL_UINT8(2u, tfw_mock_last_spi_clkdiv());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_mock_last_spi_lsb());
}

/*
 * WHO HOLDS THE SPI PINS (#1712).
 *
 * SPI is off after boot, and takes MOSI, SCK and SS at its first use until
 * reset. bus.c's record of that outlives tfw_mock_reset, so main() runs the
 * cases that need SPI off before every case that switches it on, and a driver's
 * start runs in a child process.
 */
static const uint8_t SPI_PINS[] = { 11u, 13u, 10u };   /* MOSI, SCK, SS */

static void expect_spi_holds(uint8_t want)
{
    unsigned pin;

    for (pin = 0u; pin < 256u; pin++) {
        uint8_t is_spi = memchr(SPI_PINS, (int)pin, sizeof SPI_PINS) != NULL;

        TEST_ASSERT_EQUAL_UINT8_MESSAGE(want && is_spi, tfw_bus_spi_holds((tfw_pin_t)pin),
                                        "the pins SPI holds");
    }
}

static void expect_spi_off(void)
{
    expect_spi_holds(0u);
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_mock_last_spi_mode());
    TEST_ASSERT_EQUAL_UINT8(0u, spi_calls);
}

static void expect_spi_on_with_the_defaults(void)
{
    expect_spi_holds(1u);
    TEST_ASSERT_EQUAL_UINT8(TFW_SPI_DEFAULT_MODE, tfw_mock_last_spi_mode());
    TEST_ASSERT_EQUAL_UINT8(TFW_SPI_DEFAULT_CLKDIV, tfw_mock_last_spi_clkdiv());
    TEST_ASSERT_EQUAL_UINT8(TFW_SPI_DEFAULT_LSB_FIRST, tfw_mock_last_spi_lsb());
}

static tfw_status_t spi_config(uint8_t mode, uint8_t clkdiv, uint8_t lsb_first)
{
    return run(TFW_CMD_SPI_CONFIG, (const uint8_t[]){ mode, clkdiv, lsb_first }, 3u);
}

static tfw_status_t spi_xfer(tfw_pin_t cs)
{
    return run(TFW_CMD_SPI_XFER, (const uint8_t[]){ cs, 0x5Au }, 2u);
}

static tfw_status_t hold(tfw_pin_t pin)
{
    return run(TFW_CMD_TIMER_SET, (const uint8_t[]){ pin, 1u, 0xE8u, 3u, 0u, 0u }, 6u);
}

static tfw_status_t cancel(tfw_pin_t pin)
{
    return run(TFW_CMD_TIMER_CANCEL, (const uint8_t[]){ pin, 0u }, 2u);
}

static tfw_status_t pwm(tfw_pin_t pin, uint8_t duty)
{
    return run(TFW_CMD_PWM_WRITE, (const uint8_t[]){ pin, duty }, 2u);
}

static tfw_status_t tone(tfw_pin_t pin)
{
    return run(TFW_CMD_TONE, (const uint8_t[]){ pin, 0xE8u, 3u }, 3u);
}

static void expect_spi_is_busy(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, spi_config(3u, 2u, 1u));
    expect_spi_off();
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, spi_xfer(9u));
    expect_spi_off();
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_writer_len(&w));
}

static void test_spi_does_not_take_a_pin_under_a_hold_pwm_or_tone(void)
{
    uint8_t i;

    expect_spi_off();
    for (i = 0u; i < sizeof SPI_PINS; i++) {
        TEST_ASSERT_EQUAL(TFW_OK, hold(SPI_PINS[i]));
        expect_spi_is_busy();
        TEST_ASSERT_EQUAL(TFW_OK, cancel(SPI_PINS[i]));
    }

    TEST_ASSERT_EQUAL(TFW_OK, pwm(10u, 128u));
    expect_spi_is_busy();
    TEST_ASSERT_EQUAL(TFW_OK, pwm(10u, 0u));

    TEST_ASSERT_EQUAL(TFW_OK, tone(11u));
    expect_spi_is_busy();
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_NO_TONE, NULL, 0u));

    /* Still ordinary pins: SPI took none of them on the way. */
    for (i = 0u; i < sizeof SPI_PINS; i++) {
        TEST_ASSERT_EQUAL(TFW_OK,
            run(TFW_CMD_DIGITAL_WRITE, (const uint8_t[]){ SPI_PINS[i], 0u }, 2u));
    }
}

static void test_a_refused_spi_command_takes_no_pin(void)
{
    static const struct {
        uint8_t      cmd, len, p[3];
        tfw_status_t want;
    } REFUSED[] = {
        { TFW_CMD_SPI_CONFIG, 3u, { 4u, 0u, 0u },      TFW_ERR_RANGE },
        { TFW_CMD_SPI_CONFIG, 3u, { 0u, 4u, 0u },      TFW_ERR_RANGE },
        { TFW_CMD_SPI_CONFIG, 3u, { 0u, 0u, 2u },      TFW_ERR_RANGE },
        { TFW_CMD_SPI_CONFIG, 2u, { 0u, 0u, 0u },      TFW_ERR_BAD_ARGC },
        { TFW_CMD_SPI_XFER,   1u, { 10u, 0u, 0u },     TFW_ERR_BAD_ARGC },
        { TFW_CMD_SPI_XFER,   2u, { 1u, 0x5Au, 0u },   TFW_ERR_PROTECTED_REGION },
        { TFW_CMD_SPI_XFER,   2u, { 11u, 0x5Au, 0u },  TFW_ERR_PROTECTED_REGION },
        { TFW_CMD_SPI_XFER,   2u, { 13u, 0x5Au, 0u },  TFW_ERR_PROTECTED_REGION },
        { TFW_CMD_SPI_XFER,   2u, { 0xFFu, 0x5Au, 0u }, TFW_ERR_BAD_PIN },
    };
    uint8_t i;

    for (i = 0u; i < sizeof REFUSED / sizeof REFUSED[0]; i++) {
        TEST_ASSERT_EQUAL(REFUSED[i].want, run(REFUSED[i].cmd, REFUSED[i].p, REFUSED[i].len));
        expect_spi_off();
    }

    /* A setting the peripheral refuses leaves the pins free as well. */
    tfw_mock_bus_init_fails(TFW_ERR_UNSUPPORTED);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, spi_config(3u, 2u, 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, spi_xfer(10u));
    expect_spi_off();
}

/* Runs fn in a child, whose bus.c record is gone with it. */
static void in_a_child(void (*fn)(void))
{
    pid_t pid;
    int   st = 0;

    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        if (TEST_PROTECT()) {
            fn();
        }
        fflush(stdout);
        _exit(Unity.CurrentTestFailed ? 1 : 0);
    }
    TEST_ASSERT_TRUE(pid > 0);
    TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &st, 0));
    TEST_ASSERT_TRUE(WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static tfw_status_t start_ethernet(void)
{
    tfw_pinref_t cs;

    return w5x_bus_init(&cs);
}

static void driver_takes_the_pins(tfw_status_t (*start)(void))
{
    TEST_ASSERT_EQUAL(TFW_OK, hold(13u));
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, start());
    expect_spi_off();
    TEST_ASSERT_EQUAL(TFW_OK, cancel(13u));
    TEST_ASSERT_EQUAL(TFW_OK, start());
    expect_spi_on_with_the_defaults();
}

static void the_store_takes_the_pins(void)    { driver_takes_the_pins(tfw_store_init); }
static void the_ethernet_takes_the_pins(void) { driver_takes_the_pins(start_ethernet); }

static void test_an_spi_driver_takes_the_pins_at_its_start(void)
{
    in_a_child(the_store_takes_the_pins);
    in_a_child(the_ethernet_takes_the_pins);
    expect_spi_off();
}

static void test_the_first_spi_command_switches_spi_on_with_the_defaults(void)
{
    expect_spi_off();
    TEST_ASSERT_EQUAL(TFW_OK, spi_xfer(9u));
    TEST_ASSERT_EQUAL_UINT8(1u, spi_calls);
    expect_spi_on_with_the_defaults();

    /* Only the first: a later transfer keeps what SPI_CONFIG set. */
    TEST_ASSERT_EQUAL(TFW_OK, spi_config(3u, 2u, 1u));
    TEST_ASSERT_EQUAL(TFW_OK, spi_xfer(9u));
    TEST_ASSERT_EQUAL_UINT8(3u, tfw_mock_last_spi_mode());
    TEST_ASSERT_EQUAL_UINT8(2u, tfw_mock_last_spi_clkdiv());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_mock_last_spi_lsb());
    expect_spi_holds(1u);
}

static void test_timer_pwm_tone_and_onewire_on_an_spi_pin_are_reserved(void)
{
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_OK, spi_config(0u, 3u, 0u));
    for (i = 0u; i < sizeof SPI_PINS; i++) {
        const uint8_t ow[2] = { SPI_PINS[i], 1u };

        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, hold(SPI_PINS[i]));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, pwm(SPI_PINS[i], 128u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_ONEWIRE_RESET, ow, 1u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_ONEWIRE_WRITE, ow, 2u));
        TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, run(TFW_CMD_ONEWIRE_READ, ow, 2u));
    }
    /* A tone has one pin, MOSI on this board. */
    TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, tone(TFW_TONE_PIN));
}

static void test_spi_xfer_keeps_ss_as_chip_select_and_refuses_mosi_and_sck(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, spi_xfer(10u));
    TEST_ASSERT_EQUAL(TFW_OK, spi_xfer(10u));      /* and once SPI holds it */
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION, spi_xfer(11u));
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION, spi_xfer(13u));
    TEST_ASSERT_EQUAL_UINT8(2u, spi_calls);
}

int main(void)
{
    UNITY_BEGIN();
    /* SPI is off in these, and the last of them switches it on. */
    RUN_TEST(test_spi_does_not_take_a_pin_under_a_hold_pwm_or_tone);
    RUN_TEST(test_a_refused_spi_command_takes_no_pin);
    RUN_TEST(test_an_spi_driver_takes_the_pins_at_its_start);
    RUN_TEST(test_the_first_spi_command_switches_spi_on_with_the_defaults);

    RUN_TEST(test_an_i2c_transfer_reaches_the_addressed_device);
    RUN_TEST(test_the_secure_elements_address_is_refused);
    RUN_TEST(test_the_reserved_address_is_refused_even_with_no_element_present);
    RUN_TEST(test_the_click_boards_element_address_is_refused);
    RUN_TEST(test_the_optiga_address_reaches_the_bus_without_its_transport);
    RUN_TEST(test_an_address_beyond_seven_bits_is_refused);
    RUN_TEST(test_a_read_longer_than_a_reply_can_carry_is_refused);
    RUN_TEST(test_the_highest_seven_bit_address_reaches_the_bus);
    RUN_TEST(test_a_transfer_of_the_largest_reply_is_accepted_on_every_bus);
    RUN_TEST(test_an_spi_transfer_returns_the_bytes_clocked_in);
    RUN_TEST(test_an_spi_transfer_is_full_duplex);
    RUN_TEST(test_a_reserved_chip_select_is_refused);
    RUN_TEST(test_a_onewire_reset_reports_presence);
    RUN_TEST(test_a_onewire_sensor_exchange_needs_no_sensor_code_in_firmware);
    RUN_TEST(test_onewire_on_a_reserved_pin_is_refused);
    RUN_TEST(test_a_onewire_read_on_a_reserved_or_in_use_pin_is_refused);
    RUN_TEST(test_a_zero_length_bus_transfer_is_refused);
    RUN_TEST(test_i2c_config_applies_a_clock_within_range);
    RUN_TEST(test_i2c_config_refuses_a_clock_below_the_floor);
    RUN_TEST(test_i2c_config_refuses_a_clock_above_the_ceiling);
    RUN_TEST(test_i2c_config_rejects_the_wrong_argument_count);
    RUN_TEST(test_spi_config_applies_mode_clkdiv_and_bit_order);
    RUN_TEST(test_spi_config_refuses_a_mode_past_three);
    RUN_TEST(test_spi_config_refuses_a_clkdiv_past_three);
    RUN_TEST(test_spi_config_refuses_a_bit_order_past_one);
    RUN_TEST(test_spi_config_rejects_the_wrong_argument_count);
    RUN_TEST(test_bus_init_applies_the_config_defaults);
    RUN_TEST(test_timer_pwm_tone_and_onewire_on_an_spi_pin_are_reserved);
    RUN_TEST(test_spi_xfer_keeps_ss_as_chip_select_and_refuses_mosi_and_sck);
    return UNITY_END();
}
