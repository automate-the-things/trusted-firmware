/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The external store with its chip select on a pin that has no digital port
 * (board_profile_nocs.h). The board lookup refuses the pin, so the store
 * reports itself unsupported and leaves the SPI bus as it was: off, its pins
 * free, and no other chip's select driven.
 */

#include "unity.h"
#include "bus.h"
#include "hal_mock.h"
#include "ota_store.h"
#include "sched.h"
#include "tfw/board.h"
#include "tfw/config.h"

void setUp(void)
{
    tfw_sched_init();
    tfw_bus_init();
    tfw_mock_reset();
}
void tearDown(void) { }

static void test_the_chip_select_pin_has_no_digital_port(void)
{
    tfw_pinref_t cs;

    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_board_pin(TFW_OTA_STORE_CS_PIN, &cs));
}

static void test_init_refuses_a_chip_select_with_no_port_and_leaves_spi_off(void)
{
    static const tfw_pin_t PINS[] = { TFW_SPI_PIN_MOSI, TFW_SPI_PIN_SCK, TFW_SPI_PIN_SS,
                                      TFW_ETH_CS_PIN, TFW_ETH_SD_CS_PIN };
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_store_init());
    TEST_ASSERT_EQUAL_UINT8(0xFFu, tfw_mock_last_spi_mode());
    for (i = 0u; i < sizeof PINS; i++) {
        tfw_pinref_t pin;

        TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_spi_holds(PINS[i]));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_board_pin(PINS[i], &pin));
        TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_pin_is_output(pin.port, pin.bit));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_chip_select_pin_has_no_digital_port);
    RUN_TEST(test_init_refuses_a_chip_select_with_no_port_and_leaves_spi_off);
    return UNITY_END();
}
