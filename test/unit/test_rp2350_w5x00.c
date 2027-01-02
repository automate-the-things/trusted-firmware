/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The Ethernet rows of the Pico 2 W from the link down to SPI0's registers:
 * src/net/w5x00.c and one chip file, over src/caps/bus.c and the rp2350's
 * hal_bus.c, pl022.c and hal_gpio.c, with the board's own pins. spi_model.c is
 * SPI0 and the pads; each frame it carries goes to the W5100 or W5500 of
 * w5x00_model.c. Built twice: W5X_TEST_CHIP is 1 with w5100.c linked and 2
 * with w5500.c.
 *
 * w5x00_model.c stands in for the HAL elsewhere, so its four HAL functions are
 * renamed wire_* here (mk/host.mk) and the HAL under test is the port's.
 */

#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "bus.h"
#include "tfw/board.h"
#include "tfw/crypto.h"
#include "tfw/eth.h"
#include "tfw/hal.h"
#include "spi_model.h"
#include "w5x00_model.h"

#define CHIP      ((uint8_t)W5X_TEST_CHIP)
#define FRAME     4u                 /* both chip files send four-byte frames */
#define GPIO_CS   17u
#define GPIO_SCK  18u
#define GPIO_MOSI 19u
#define S_SR      0x03u              /* the socket's status register */

tfw_status_t wire_spi_init(uint8_t mode, uint8_t clkdiv, uint8_t lsb);
tfw_status_t wire_spi_xfer(const tfw_pinref_t *cs, const uint8_t *wr, uint8_t *rd,
                           uint8_t len);

/* Nothing holds a pin for a timed pulse here: sched.c is not linked. */
uint8_t tfw_sched_holds(tfw_pin_t pin)
{
    (void)pin;
    return 0u;
}

/* bus.c's I2C handler asks; no case here runs it. */
tfw_crypto_tier_t tfw_crypto_tier(void)
{
    return (tfw_crypto_tier_t)0;
}

static const tfw_netcfg_t cfg = {
    { 0x02u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u },
    { 192u, 0u, 2u, 10u },
    { 255u, 255u, 255u, 0u },
    { 192u, 0u, 2u, 1u },
    { 192u, 0u, 2u, 20u },
    7020u,
    0u                                         /* static addresses */
};

static uint8_t  s_frame[FRAME];
static uint8_t  s_got;
static unsigned s_frames;

/* One byte of the chip's frame. The chip's model takes a frame whole, and the
 * chip's data is in its last byte; a W5100 answers the three before it with
 * 0, 1 and 2. The model answers only in the chip's SPI modes, so it is told
 * the one SPI0 is in: SSPCR0's SPO (bit 6) and SPH (bit 7). */
static uint8_t chip_byte(uint8_t mosi)
{
    static const tfw_pinref_t k_cs = { .port = 0u, .bit = GPIO_CS };
    uint32_t cr0 = rp_spi.cr0;
    uint8_t rd[FRAME];
    uint8_t at = s_got;

    s_frame[at] = mosi;
    if (at + 1u < FRAME) {
        s_got++;
        return at;
    }
    s_got = 0u;
    s_frames++;
    (void)wire_spi_init((uint8_t)(((cr0 >> 5) & 2u) | ((cr0 >> 7) & 1u)), 0u, 0u);
    (void)wire_spi_xfer(&k_cs, s_frame, rd, FRAME);
    return rd[FRAME - 1u];
}

void setUp(void)
{
    rp_spi_reset();
    rp_spi.device = chip_byte;
    w5x_model_reset(CHIP);
    tfw_bus_init();
    s_got    = 0u;
    s_frames = 0u;
}

void tearDown(void)
{
}

static void test_the_link_comes_up_through_spi0(void)
{
    static const uint8_t k_msg[] = { 0x54u, 0x46u, 0x57u };
    uint8_t got[sizeof k_msg];
    uint8_t b = 0u;
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_eth_start(&cfg, 50000u));
    for (i = 0u; i < 4u; i++) {
        TEST_ASSERT_EQUAL_UINT8(cfg.ip[i], w5x_model_common((uint16_t)(0x0Fu + i)));
    }
    TEST_ASSERT_EQUAL_UINT8(0x15u, w5x_model_sock(S_SR));          /* SYNSENT */
    w5x_model_peer_accept();
    TEST_ASSERT_EQUAL_UINT8(TFW_ETH_UP, tfw_eth_state());

    for (i = 0u; i < sizeof k_msg; i++) {
        TEST_ASSERT_EQUAL_UINT8(1u, tfw_eth_tx(k_msg[i]));
    }
    tfw_eth_send();
    TEST_ASSERT_EQUAL_UINT16(sizeof k_msg, w5x_model_peer_recv(got, sizeof got));
    TEST_ASSERT_EQUAL_MEMORY(k_msg, got, sizeof k_msg);

    TEST_ASSERT_EQUAL_UINT16(1u, w5x_model_peer_send(&k_msg[1], 1u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_eth_rx(&b));
    TEST_ASSERT_EQUAL_HEX8(k_msg[1], b);

    /* Every frame was whole, on SPI0's own pins, with the block awake. */
    TEST_ASSERT_TRUE(s_frames > 0u);
    TEST_ASSERT_EQUAL_UINT8(0u, s_got);
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.cut_short);
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.own_pulses);
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.in_reset);
}

/* A module on this board has one select and no SD card, so both macros name
 * its pin, and the driver's "SD select high" parks the chip's. */
static void test_one_select_for_both_macros_is_parked_high(void)
{
    tfw_pinref_t cs;

    TEST_ASSERT_EQUAL_UINT8(15u, TFW_ETH_CS_PIN);
    TEST_ASSERT_EQUAL_UINT8(TFW_ETH_CS_PIN, TFW_ETH_SD_CS_PIN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_board_pin(TFW_ETH_CS_PIN, &cs));
    TEST_ASSERT_EQUAL_UINT8(GPIO_CS, cs.bit);

    TEST_ASSERT_EQUAL(TFW_OK, tfw_eth_start(&cfg, 50000u));
    rp_spi_settle();
    TEST_ASSERT_BITS_HIGH(1uL << GPIO_CS, rp_spi.out);
    TEST_ASSERT_BITS_HIGH(1uL << GPIO_CS, rp_spi.oe);
    TEST_ASSERT_EQUAL_UINT8(1u, rp_spi.cs_level);
    /* The first thing on the wire is a frame: the pin went out high. */
    TEST_ASSERT_EQUAL_STRING_LEN("[ ", rp_spi_log(), 2u);
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.cut_short);
}

static void test_the_driver_holds_sck_and_mosi_from_its_start(void)
{
    tfw_pinref_t ref;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_board_pin(TFW_SPI_PIN_SCK, &ref));
    TEST_ASSERT_EQUAL_UINT8(GPIO_SCK, ref.bit);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_board_pin(TFW_SPI_PIN_MOSI, &ref));
    TEST_ASSERT_EQUAL_UINT8(GPIO_MOSI, ref.bit);

    TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_spi_holds(TFW_SPI_PIN_SCK));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_bus_spi_holds(TFW_SPI_PIN_MOSI));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_eth_start(&cfg, 50000u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_bus_spi_holds(TFW_SPI_PIN_SCK));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_bus_spi_holds(TFW_SPI_PIN_MOSI));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_link_comes_up_through_spi0);
    RUN_TEST(test_one_select_for_both_macros_is_parked_high);
    RUN_TEST(test_the_driver_holds_sck_and_mosi_from_its_start);
    return UNITY_END();
}
