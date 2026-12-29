/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * When an Ethernet image without an external store switches SPI on: not at
 * boot, but when the controller's driver first starts, which the link asks for
 * only once a valid network block loads. Until then every SPI pin is free. The
 * link and the W5500 driver are the real ones; the mock's bus answers zeroes,
 * so the driver takes the bus and then finds no controller.
 */

#include <string.h>
#include "unity.h"
#include "bus.h"
#include "hal_mock.h"
#include "ota_stage.h"
#include "sched.h"
#include "tfw/board.h"
#include "tfw/config.h"
#include "tfw/eth.h"
#include "tfw/link.h"

#define LONGEST_BACKOFF_MS 64000u

/* 02:00:00:00:00:01 at 192.0.2.10/24 via 192.0.2.1, endpoint 192.0.2.20:7020:
 * the block of test_link_eth.c. */
static const uint8_t NETCFG[TFW_NETCFG_LEN] = {
    'T', 'F', 'N', 'C', 0x01, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
    192, 0, 2, 10,   255, 255, 255, 0,   192, 0, 2, 1,   192, 0, 2, 20,
    0x1B, 0x6C,
    0x79, 0xF8,
};

/* The link keeps its backoff across tests, so the clock only moves on. */
static tfw_ms_t clock_ms;

static void poll_when_due(void)
{
    clock_ms += LONGEST_BACKOFF_MS + 1u;
    tfw_mock_set_millis(clock_ms);
    tfw_link_poll();
}

/* What main.c runs before its first pass, as far as it reaches SPI. */
void setUp(void)
{
    tfw_mock_reset();
    tfw_bus_init();
    tfw_stage_init();
    tfw_sched_init();
}
void tearDown(void) { }

static void test_an_empty_configuration_holds_no_pin(void)
{
    uint16_t pin;
    uint8_t  i;

    for (i = 0u; i < 4u; i++) {
        poll_when_due();
    }
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_mock_last_spi_mode());
    for (pin = 0u; pin <= 0xFFu; pin++) {
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_spi_holds((tfw_pin_t)pin));
    }
}

static void test_a_valid_configuration_takes_the_pins_at_the_next_attempt(void)
{
    memcpy(tfw_mock_eeprom() + TFW_NETCFG_ADDR, NETCFG, sizeof NETCFG);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_spi_holds(TFW_SPI_PIN_SCK));

    poll_when_due();

    TEST_ASSERT_EQUAL_UINT8(1u, tfw_bus_spi_holds(TFW_SPI_PIN_MOSI));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_bus_spi_holds(TFW_SPI_PIN_SCK));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_bus_spi_holds(TFW_SPI_PIN_SS));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_an_empty_configuration_holds_no_pin);
    RUN_TEST(test_a_valid_configuration_takes_the_pins_at_the_next_attempt);
    return UNITY_END();
}
