/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * I2C on an ELEMENT build -- a separate binary from test_bus.c, for the
 * same reason test_atecc.c and test_alias.c are: the crypto tier is a
 * link-time choice, exactly like the HAL, and I2C_CONFIG's refusal
 * and the rate the first I2C_XFER starts the bus at are what depends on the
 * linked tier in src/caps/bus.c. test_bus.c links the
 * software tier, which has no shared bus to protect and can never observe
 * either; this binary links the real ATECC608A driver and provider
 * against the software element (test/model/atecc608a.c) as the I2C HAL, so
 * tfw_crypto_tier() genuinely reports TFW_CRYPTO_SECURE_ELEMENT rather than a
 * mock pretending to.
 *
 * bus.c is one translation unit for all three buses (see its own header
 * comment), so linking it here for I2C also requires SPI's and
 * 1-Wire's HAL functions to resolve. This suite never issues an SPI or
 * 1-Wire command, so those five are guard stubs in the same spirit as
 * test/integration/simavr/boot_harness.c's: reaching one is a wiring
 * mistake, not a case to handle.
 *
 * mk/host.mk builds it with a TFW_I2C_DEFAULT_HZ that is not the element's
 * rate, so the rate I2C_XFER starts the bus at tells which of the two it took.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity.h"
#include "bus.h"
#include "atecc608a_model.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "tfw/status.h"
#include "tfw/boot.h"

/* tfw_crypto_tier() reports what tfw_crypto_init() found, not a link-time
 * constant -- so the element must actually wake, through the same path a real
 * boot takes, before this build's tier is TFW_CRYPTO_SECURE_ELEMENT. */
/*
 * src/crypto/atecc608a/provider.c's tfw_crypto_init drains any handed-off CDI
 * through src/core/handoff.c, which is linked here for exactly that call.
 * No handoff exists in this suite, so a zeroed buffer is this stub's whole
 * job -- the same arrangement test_atecc.c uses.
 */
static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];
uint8_t *tfw_hal_handoff_block(void) { return test_handoff; }

void setUp(void)
{
    tfw_model_reset();
    memset(test_handoff, 0, sizeof test_handoff);
    tfw_crypto_init();
    tfw_bus_init();
}

void tearDown(void) {}

static tfw_status_t trap(const char *what)
{
    fprintf(stderr, "test_bus_element called %s; this suite is I2C only\n", what);
    abort();
}

tfw_status_t tfw_hal_spi_init(uint8_t mode, uint8_t clkdiv, uint8_t lsb_first)
{
    (void)mode; (void)clkdiv; (void)lsb_first;
    return trap("the SPI init HAL");
}

tfw_status_t tfw_hal_spi_xfer(const tfw_pinref_t *cs, const uint8_t *wr,
                            uint8_t *rd, uint8_t len)
{
    (void)cs; (void)wr; (void)rd; (void)len;
    return trap("the SPI transfer HAL");
}

tfw_status_t tfw_hal_ow_reset(const tfw_pinref_t *p, uint8_t *out_presence)
{
    (void)p; (void)out_presence;
    return trap("the 1-Wire reset HAL");
}

tfw_status_t tfw_hal_ow_write(const tfw_pinref_t *p, const uint8_t *buf, uint8_t len)
{
    (void)p; (void)buf; (void)len;
    return trap("the 1-Wire write HAL");
}

tfw_status_t tfw_hal_ow_read(const tfw_pinref_t *p, uint8_t *buf, uint8_t len)
{
    (void)p; (void)buf; (void)len;
    return trap("the 1-Wire read HAL");
}

static uint8_t     inbuf[4];
static uint8_t     outbuf[8];
static tfw_reader_t r;
static tfw_writer_t w;

static tfw_status_t run_config(uint32_t hz)
{
    inbuf[0] = (uint8_t)(hz & 0xFFu);
    inbuf[1] = (uint8_t)((hz >> 8) & 0xFFu);
    inbuf[2] = (uint8_t)((hz >> 16) & 0xFFu);
    inbuf[3] = (uint8_t)((hz >> 24) & 0xFFu);
    tfw_reader_init(&r, inbuf, (uint8_t)sizeof inbuf);
    tfw_writer_init(&w, outbuf, (uint8_t)sizeof outbuf);
    return tfw_i2c_cmd_config(&r, &w);
}

/*
 * THE ACTUAL REGRESSION. tfw_atecc_wake() needs this exact TWI peripheral at
 * or below 100 kHz for its wake pulse (src/crypto/atecc608a/atecc.c), and
 * reasserts that rate before every wake regardless of what I2C_CONFIG last
 * set. Without this refusal, a host retuning the bus for an unrelated sensor
 * would have every later element operation silently fail until reboot --
 * which is exactly the bug a review of this issue's first pass found.
 */
static void test_i2c_config_is_refused_on_a_secure_element_build(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION, run_config(100000uL));
}

/* Refused before the range check, not instead of it: a value that is ALSO out
 * of range must not be seen to fail for the wrong reason on this build. */
static void test_the_refusal_precedes_the_range_check(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION, run_config(0uL));
}

/* One byte to an address nobody answers at: the bus starts all the same. */
static tfw_status_t run_xfer(void)
{
    static const uint8_t xfer[] = { 0x20u, 0u, 0x5Au };

    tfw_reader_init(&r, xfer, (uint8_t)sizeof xfer);
    tfw_writer_init(&w, outbuf, (uint8_t)sizeof outbuf);
    return tfw_i2c_cmd_xfer(&r, &w);
}

static void test_the_first_transfer_keeps_the_elements_rate(void)
{
    TEST_ASSERT_NOT_EQUAL_UINT32(TFW_ELEMENT_I2C_HZ, TFW_I2C_DEFAULT_HZ);
    TEST_ASSERT_EQUAL(TFW_ERR_NACK, run_xfer());
    TEST_ASSERT_TRUE(tfw_bus_i2c_holds(TFW_I2C_PIN_SDA));
    TEST_ASSERT_EQUAL_UINT32(TFW_ELEMENT_I2C_HZ, tfw_model_i2c_hz());
}

/* With no element there is no rate to keep, as I2C_CONFIG then has nothing to
 * refuse for. */
static void test_the_first_transfer_takes_the_default_rate_when_no_element_answers(void)
{
    tfw_model_set_absent(1);
    tfw_crypto_init();
    TEST_ASSERT_EQUAL(TFW_ERR_NACK, run_xfer());
    TEST_ASSERT_EQUAL_UINT32(TFW_I2C_DEFAULT_HZ, tfw_model_i2c_hz());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_i2c_config_is_refused_on_a_secure_element_build);
    RUN_TEST(test_the_refusal_precedes_the_range_check);
    RUN_TEST(test_the_first_transfer_keeps_the_elements_rate);
    RUN_TEST(test_the_first_transfer_takes_the_default_rate_when_no_element_answers);
    return UNITY_END();
}
