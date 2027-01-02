/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The RP2350's SPI0 master, hal_bus.c over pl022.c, against the register model
 * in test/model/cortex-m/rp2350/spi_model.c. The suite is built with
 * TFW_CM_SPI; hal_bus.c is linked a second time without it, its functions
 * renamed nospi_*, for the image that has no SPI. Register values are literals
 * from the datasheet ([RP-DS] release 8 §12.3.5).
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "tfw/hal.h"
#include "spi_model.h"

tfw_status_t nospi_spi_init(uint8_t mode, uint8_t clkdiv, uint8_t lsb_first);
tfw_status_t nospi_spi_xfer(const tfw_pinref_t *cs, const uint8_t *wr,
                            uint8_t *rd, uint8_t len);

#define RESET_SPI0 (1u << 18)

static const tfw_pinref_t k_cs = { .port = 0u, .bit = 17u };

void setUp(void)
{
    rp_spi_reset();
}

void tearDown(void)
{
}

/* A transfer that is refused before any register is touched, and that leaves
 * the caller's byte as it was. */
static void refused(tfw_status_t want, uint8_t cs_gpio)
{
    tfw_pinref_t cs = { .port = 0u, .bit = cs_gpio };
    unsigned before = rp_spi.accesses;
    uint8_t  b      = 0x5Au;

    TEST_ASSERT_EQUAL(want, tfw_hal_spi_xfer(&cs, &b, &b, 1u));
    TEST_ASSERT_EQUAL_UINT(before, rp_spi.accesses);
    TEST_ASSERT_EQUAL_HEX8(0x5Au, b);
}

/* The first case main runs: only then has no init run in this process. */
static void test_a_transfer_before_any_init_is_refused(void)
{
    refused(TFW_ERR_BAD_STATE, 17u);
}

static void test_a_transfer_after_a_failed_init_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_init(0u, 0u, 0u));
    rp_spi.stuck_in_reset = 1u;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_spi_init(0u, 0u, 1u));
    refused(TFW_ERR_BAD_STATE, 17u);
}

static void init_mode_0(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_init(0u, 0u, 0u));
}

static void test_init_takes_spi0_out_of_reset_and_sets_mode_0(void)
{
    init_mode_0();
    rp_spi_settle();
    TEST_ASSERT_EQUAL_HEX32(0u, rp_spi.reset & RESET_SPI0);
    TEST_ASSERT_EQUAL_HEX32(0x1FFFFFFFu & ~RESET_SPI0, rp_spi.reset);
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.in_reset);
    /* SCR 1 over a prescale of 2: 12 MHz / 4. SPH and SPO clear, Motorola
     * frames of 8 bits; a master, enabled. */
    TEST_ASSERT_EQUAL_HEX32(0x0107u, rp_spi.cr0);
    TEST_ASSERT_EQUAL_HEX32(2u, rp_spi.cpsr);
    TEST_ASSERT_EQUAL_HEX32(0x2u, rp_spi.cr1);
    TEST_ASSERT_EQUAL_STRING("", rp_spi_log());
}

/* SPI_CONFIG's settings: CPOL is mode bit 1, CPHA bit 0, and the divisor AVR's
 * SPR1:SPR0 picks. Each init finds the port running. */
static void test_init_sets_each_mode_and_divisor(void)
{
    static const uint8_t  k_frame[4] = { 0x07u, 0x87u, 0x47u, 0xC7u };
    static const uint32_t k_div[4]   = { 4u, 16u, 64u, 128u };
    uint8_t i;

    for (i = 0u; i < 4u; i++) {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_init(i, i, 0u));
        rp_spi_settle();
        TEST_ASSERT_EQUAL_HEX8(k_frame[i], rp_spi.cr0 & 0xFFu);
        TEST_ASSERT_EQUAL_UINT32(k_div[i], rp_spi_divider());
    }
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.cfg_while_enabled);
}

static void test_the_four_pins_take_function_f1(void)
{
    init_mode_0();
    rp_spi_settle();
    TEST_ASSERT_EQUAL_HEX32(1u, *rp_spi_other(0x40028084u));    /* GPIO16 RX */
    TEST_ASSERT_EQUAL_HEX32(1u, *rp_spi_other(0x4002808Cu));    /* GPIO17 CSn */
    TEST_ASSERT_EQUAL_HEX32(1u, *rp_spi_other(0x40028094u));    /* GPIO18 SCK */
    TEST_ASSERT_EQUAL_HEX32(1u, *rp_spi_other(0x4002809Cu));    /* GPIO19 TX */
    /* Each pad out of isolation, its input on, no pull. */
    TEST_ASSERT_EQUAL_HEX32(0x52u, *rp_spi_other(0x40038044u));
    TEST_ASSERT_EQUAL_HEX32(0x52u, *rp_spi_other(0x40038048u));
    TEST_ASSERT_EQUAL_HEX32(0x52u, *rp_spi_other(0x4003804Cu));
    TEST_ASSERT_EQUAL_HEX32(0x52u, *rp_spi_other(0x40038050u));
}

static void test_xfer_frames_the_bytes_inside_the_chip_select(void)
{
    static const uint8_t k_wr[3] = { 0x12u, 0x34u, 0x56u };
    static const uint8_t k_rd[3] = { 0xEDu, 0xCBu, 0xA9u };
    uint8_t rd[3] = { 0u, 0u, 0u };

    init_mode_0();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_xfer(&k_cs, k_wr, rd, 3u));
    TEST_ASSERT_EQUAL_STRING("[ 12 34 56 ]", rp_spi_log());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_rd, rd, 3u);
    /* The select rose after the last frame, and SPI0 framed no byte itself. */
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.cut_short);
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.own_pulses);

    /* The W5x00 driver's use: init before each transfer, one buffer. */
    init_mode_0();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_xfer(&k_cs, rd, rd, 1u));
    TEST_ASSERT_EQUAL_STRING("[ 12 34 56 ] [ ED ]", rp_spi_log());
    TEST_ASSERT_EQUAL_HEX8(0x12u, rd[0]);
}

/* Another device's transfer must not select the one on GPIO17. */
static void test_another_select_leaves_gpio17_high(void)
{
    static const tfw_pinref_t k_other = { .port = 0u, .bit = 5u };
    uint8_t b = 0x5Au;

    rp_spi.cs_gpio = 5u;
    init_mode_0();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_xfer(&k_other, &b, &b, 1u));
    TEST_ASSERT_EQUAL_STRING("[ 5A ]", rp_spi_log());
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.own_pulses);
    TEST_ASSERT_EQUAL_HEX32(1u << 17, rp_spi.out & rp_spi.oe & (1u << 17));
}

static void test_a_select_that_is_no_gpio_is_refused(void)
{
    static const tfw_pinref_t k_none = { .port = 0u, .bit = 30u };
    uint8_t b = 0x5Au;

    init_mode_0();
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_PIN, tfw_hal_spi_xfer(&k_none, &b, &b, 1u));
    TEST_ASSERT_EQUAL_STRING("", rp_spi_log());
}

/* GPIO16, 18 and 19 are MISO, SCK and MOSI: driven as a select, one would
 * leave the bus. */
static void test_a_select_on_a_bus_pin_is_refused(void)
{
    init_mode_0();
    refused(TFW_ERR_BAD_PIN, 16u);
    refused(TFW_ERR_BAD_PIN, 18u);
    refused(TFW_ERR_BAD_PIN, 19u);
}

static uint8_t answer_01(uint8_t mosi)
{
    (void)mosi;
    return 0x01u;
}

static void test_lsb_first_reverses_each_byte_both_ways(void)
{
    uint8_t b = 0x13u;

    rp_spi.device = answer_01;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_init(0u, 0u, 1u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_xfer(&k_cs, &b, &b, 1u));
    TEST_ASSERT_EQUAL_STRING("[ C8 ]", rp_spi_log());
    TEST_ASSERT_EQUAL_HEX8(0x80u, b);
}

/* The model fails a wait with no bound; here each one ends with an error. */
static void test_a_transfer_that_never_completes_ends_at_its_bound(void)
{
    uint8_t b[2] = { 0x12u, 0x34u };

    init_mode_0();
    rp_spi.stalled = 1u;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_spi_xfer(&k_cs, b, b, 2u));
    rp_spi_settle();
    TEST_ASSERT_EQUAL_UINT8(1u, rp_spi.cs_level);

    /* The frame that was under way answers no later transfer. */
    rp_spi.stalled = 0u;
    init_mode_0();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_xfer(&k_cs, b, b, 1u));
    TEST_ASSERT_EQUAL_HEX8(0xEDu, b[0]);
    TEST_ASSERT_EQUAL_STRING("[ ] [ 12 ]", rp_spi_log());
}

/* The frame a timeout left ends later, and its byte waits in the receive
 * FIFO: only the next init, which empties it, opens the port again. */
static void test_a_late_byte_is_not_the_next_transfers_first(void)
{
    uint8_t b = 0x12u;

    init_mode_0();
    rp_spi.stalled = 1u;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_spi_xfer(&k_cs, &b, &b, 1u));
    rp_spi_settle();
    rp_spi.stalled = 0u;
    rp_spi.busy    = 0u;
    rp_spi.rx[0]   = 0xA5u;
    rp_spi.rx_n    = 1u;
    refused(TFW_ERR_BAD_STATE, 17u);

    init_mode_0();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_spi_xfer(&k_cs, &b, &b, 1u));
    TEST_ASSERT_EQUAL_HEX8(0xEDu, b);
}

static void test_a_block_that_stays_in_reset_fails_init(void)
{
    rp_spi.stuck_in_reset = 1u;
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, tfw_hal_spi_init(0u, 0u, 0u));
    rp_spi_settle();
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.in_reset);
    TEST_ASSERT_EQUAL_HEX32(0x1Fu, *rp_spi_other(0x40028094u));
}

static void test_without_the_switch_spi_is_unsupported(void)
{
    uint8_t b = 0x5Au;

    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, nospi_spi_init(0u, 0u, 0u));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, nospi_spi_xfer(&k_cs, &b, &b, 1u));
    TEST_ASSERT_EQUAL_UINT(0u, rp_spi.accesses);
    TEST_ASSERT_EQUAL_HEX8(0x5Au, b);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_transfer_before_any_init_is_refused);
    RUN_TEST(test_a_transfer_after_a_failed_init_is_refused);
    RUN_TEST(test_init_takes_spi0_out_of_reset_and_sets_mode_0);
    RUN_TEST(test_init_sets_each_mode_and_divisor);
    RUN_TEST(test_the_four_pins_take_function_f1);
    RUN_TEST(test_xfer_frames_the_bytes_inside_the_chip_select);
    RUN_TEST(test_another_select_leaves_gpio17_high);
    RUN_TEST(test_a_select_that_is_no_gpio_is_refused);
    RUN_TEST(test_a_select_on_a_bus_pin_is_refused);
    RUN_TEST(test_lsb_first_reverses_each_byte_both_ways);
    RUN_TEST(test_a_transfer_that_never_completes_ends_at_its_bound);
    RUN_TEST(test_a_late_byte_is_not_the_next_transfers_first);
    RUN_TEST(test_a_block_that_stays_in_reset_fails_init);
    RUN_TEST(test_without_the_switch_spi_is_unsupported);
    return UNITY_END();
}
