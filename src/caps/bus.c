/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * I2C, SPI and 1-Wire as generic primitives -- with one carve-out.
 *
 * THE SECURE ELEMENT IS NOT REACHABLE THROUGH THESE.
 *
 * A generic I2C command that could address any device on the bus could address
 * the ATECC608C, which sits on that same bus. That would let a host talk to the
 * element directly, around the firmware's crypto layer: reading its
 * configuration, exhausting its monotonic counters, or issuing commands the
 * attestation path assumes only it issues. The device's own root of trust would
 * be an ordinary peripheral.
 *
 * So the element's address is refused here, and reported as reserved in CAPS so
 * a host learns about it by discovery rather than by failure. The same applies
 * to a TPM's chip-select on SPI.
 *
 * This is the second place where "expose the hardware generically" and "be a
 * trusted device" conflict; the EEPROM region is the first. In both, the answer
 * is a narrow, named, discoverable exclusion rather than a weaker primitive.
 */

#include "bus.h"
#include "gpio.h"
#include "pwm.h"
#include "sched.h"
#include "tfw/board.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"

/* The largest transfer a reply can carry. */
#define TFW_BUS_MAX ((uint8_t)(TFW_MAX_PAYLOAD - 1u))

/* The SPI settings of the host's transfers, in one byte with the "on" bit. */
#define SPI_ON 0x80u
#define SPI_SETTINGS(mode, clkdiv, lsb_first) \
    ((uint8_t)(SPI_ON | (mode) | ((unsigned)(clkdiv) << 2) | ((unsigned)(lsb_first) << 4)))
#define SPI_DEFAULTS SPI_SETTINGS(TFW_SPI_DEFAULT_MODE, TFW_SPI_DEFAULT_CLKDIV, \
                                  TFW_SPI_DEFAULT_LSB_FIRST)

/* 0 until something switches SPI on, then the host's settings until reset. A
 * driver sets its own in the peripheral before each of its transactions, so
 * the peripheral does not keep the host's. */
static uint8_t g_spi;

/* 1 from the first accepted I2C command until reset. */
static uint8_t g_i2c;

/*
 * Both buses are off until their first use (tfw_bus_i2c_take,
 * tfw_bus_spi_take): their pins are ordinary pins until then.
 *
 * mk/firmware.mk's BUS_SRCS links this file whole, with hal_bus.c, whenever
 * any of I2C, SPI or 1-Wire is on. Only the ATtiny85 gates all three off (see
 * mk/firmware.mk's BUS_OFF). A board that lacks some of the three (for example
 * the FRDM-IMX95 M7, I2C without SPI or 1-Wire) has stubs in its hal_bus.c
 * that answer TFW_ERR_UNSUPPORTED.
 *
 * An element's driver switches the I2C peripheral on for itself, at the rate it
 * needs, and does not come through here. tfw_i2c_cmd_config (below) says why an
 * element build lets no host change that rate.
 */
void tfw_bus_init(void)
{
    g_spi = 0u;
    g_i2c = 0u;
}

/* 1 while a timed hold, PWM or a tone is on the pin, which a bus then leaves
 * alone. 0 for 0xFF, the number config.h gives a bus pin the board has not. */
static uint8_t pin_busy(tfw_pin_t pin)
{
    return (uint8_t)(pin < TFW_PIN_COUNT &&
                     (tfw_sched_holds(pin) || tfw_pwm_holds(pin) || tfw_tone_holds(pin)));
}

uint8_t tfw_bus_i2c_holds(tfw_pin_t pin)
{
    /* 0xFF, config.h's number for a pin the board has not, is no pin. */
    return (uint8_t)(g_i2c && pin < TFW_PIN_COUNT &&
                     (pin == TFW_I2C_PIN_SDA || pin == TFW_I2C_PIN_SCL));
}

static uint8_t spi_pin(tfw_pin_t pin)
{
    return (uint8_t)(pin == TFW_SPI_PIN_MOSI || pin == TFW_SPI_PIN_SCK ||
                     pin == TFW_SPI_PIN_SS);
}

uint8_t tfw_bus_spi_holds(tfw_pin_t pin)
{
    /* 0xFF is no pin here either. */
    return (uint8_t)(g_spi && pin < TFW_PIN_COUNT && spi_pin(pin));
}

/* Switches I2C on at this rate, or changes the rate once it is on. The first
 * call takes SDA and SCL, unless something else holds one of them. */
static tfw_status_t i2c_start(uint32_t hz)
{
    tfw_status_t st;

    if (pin_busy(TFW_I2C_PIN_SDA) || pin_busy(TFW_I2C_PIN_SCL)) {
        return TFW_ERR_BUSY;
    }
    st = tfw_hal_i2c_init(hz);
    if (st == TFW_OK) {
        g_i2c = 1u;
    }
    return st;
}

tfw_status_t tfw_bus_i2c_take(void)
{
    if (g_i2c) {
        return TFW_OK;
    }
    /* An element's driver already runs the bus at the element's rate. */
    return i2c_start(tfw_crypto_tier() == TFW_CRYPTO_SECURE_ELEMENT ? TFW_ELEMENT_I2C_HZ
                                                                    : TFW_I2C_DEFAULT_HZ);
}

/* Switches SPI on with these settings, or changes them once it is on. The first
 * call takes the three pins, unless something else holds one of them. */
static tfw_status_t spi_start(uint8_t settings)
{
    tfw_status_t st;

    if (pin_busy(TFW_SPI_PIN_MOSI) || pin_busy(TFW_SPI_PIN_SCK) ||
        pin_busy(TFW_SPI_PIN_SS)) {
        return TFW_ERR_BUSY;
    }
    st = tfw_hal_spi_init(settings & 0x03u, (settings >> 2) & 0x03u,
                          (settings >> 4) & 0x01u);
    if (st == TFW_OK) {
        g_spi = settings;
    }
    return st;
}

tfw_status_t tfw_bus_spi_take(void)
{
    return g_spi ? TFW_OK : spi_start(SPI_DEFAULTS);
}

tfw_status_t tfw_i2c_cmd_xfer(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t        addr = tfw_read_u8(r);
    uint8_t        rlen = tfw_read_u8(r);
    uint8_t        wlen = tfw_reader_remaining(r);
    const uint8_t *wr;
    uint8_t        rd[TFW_BUS_MAX];
    tfw_status_t    st;

    if (addr > 0x7Fu) {
        return TFW_ERR_RANGE;
    }
    /* Both: the element's address from the board profile, and the reserved
     * one hosts were told about before the element moved (config.h). */
    if (addr == TFW_I2C_RESERVED_ADDR || addr == TFW_ELEMENT_I2C_ADDR) {
        return TFW_ERR_PROTECTED_REGION;
    }
    /* And an address a driver in this build holds -- the OPTIGA Trust M's,
     * when its transport is in the object list (bus.h). */
    if (tfw_bus_i2c_held(addr)) {
        return TFW_ERR_PROTECTED_REGION;
    }
    if (rlen > TFW_BUS_MAX) {
        return TFW_ERR_RANGE;
    }
    wr = wlen ? tfw_read_blob(r, wlen) : (const uint8_t *)0;
    if (wlen && !wr) {
        return TFW_ERR_BAD_ARGC;
    }
    st = tfw_bus_i2c_take();
    if (st != TFW_OK) {
        return st;
    }
    st = tfw_hal_i2c_xfer(addr, wr, wlen, rd, rlen);
    if (st != TFW_OK) {
        return st;
    }
    if (rlen) {
        tfw_write_blob(w, rd, rlen);
    }
    return TFW_OK;
}

/* [hz:4] -- the clock tfw_hal_i2c_init() should now run the TWI peripheral at.
 * Bounded to TFW_I2C_HZ_MIN..TFW_I2C_HZ_MAX (config.h): below the floor divides
 * by a number the register cannot express meaningfully, above the ceiling is
 * past what this family's TWI peripheral is rated for.
 *
 * REFUSED OUTRIGHT ON AN ELEMENT BUILD, unconditionally, before either bound
 * is even checked -- the same shape as the element's address being refused
 * from I2C_XFER whether or not an element is fitted. tfw_atecc_wake() needs
 * this exact peripheral at or below 100 kHz for its wake pulse (see its own
 * comment) and reasserts that rate before every wake regardless of what this
 * command last set -- so a rate accepted here would be silently undone by
 * the next crypto operation, on a bus a generic sensor is also expected to
 * share. Pretending to honour it would be worse than refusing: a host that
 * asked for 250 kHz and got TFW_OK would trust the number that followed, and
 * every reading after the next attestation would be timed on a bus running
 * at 100 kHz instead. */
tfw_status_t tfw_i2c_cmd_config(tfw_reader_t *r, tfw_writer_t *w)
{
    uint32_t hz = tfw_read_u32(r);

    (void)w;
    if (tfw_crypto_tier() == TFW_CRYPTO_SECURE_ELEMENT) {
        return TFW_ERR_PROTECTED_REGION;
    }
    if (hz < TFW_I2C_HZ_MIN || hz > TFW_I2C_HZ_MAX) {
        return TFW_ERR_RANGE;
    }
    return i2c_start(hz);
}

/* Resolves a chip-select. One that is reserved -- a TPM's, or the UART's pins --
 * is refused for the same reason the element's I2C address is. So are the bus's
 * own data and clock lines, and the two I2C keeps. SS is a chip-select like any
 * other: the hardware only needs it to be an output. */
static tfw_status_t cs_resolve(tfw_pin_t cs, tfw_pinref_t *ref)
{
    tfw_status_t st = tfw_board_pin(cs, ref);

    if (st != TFW_OK) {
        return st;
    }
    if ((tfw_board_pin_flags(cs) & (TFW_PIN_RESERVED | TFW_PIN_IN_USE)) ||
        cs == TFW_SPI_PIN_MOSI || cs == TFW_SPI_PIN_SCK || tfw_bus_i2c_holds(cs)) {
        return TFW_ERR_PROTECTED_REGION;
    }
    if (TFW_SPI_PIN_CS != 0xFFu && cs != TFW_SPI_PIN_CS) {
        return TFW_ERR_BAD_PIN;
    }
    return TFW_OK;
}

typedef enum { SPI_XFER, OW_WRITE, OW_READ } pin_op_t;

/* The commands that move bytes on one named pin: [pin][bytes], or [pin][len]
 * for a 1-Wire read. One body, because each copy of the reply buffer costs its
 * own frame. */
static tfw_status_t pin_xfer(pin_op_t op, tfw_reader_t *r, tfw_writer_t *w)
{
    tfw_pin_t      pin = tfw_read_u8(r);
    uint8_t        len = (op == OW_READ) ? tfw_read_u8(r) : tfw_reader_remaining(r);
    const uint8_t *wr  = (const uint8_t *)0;
    uint8_t        rd[TFW_BUS_MAX];
    tfw_pinref_t   ref;
    tfw_status_t   st;

    if (len == 0u || len > TFW_BUS_MAX) {
        return TFW_ERR_RANGE;
    }
    st = (op == SPI_XFER) ? cs_resolve(pin, &ref) : tfw_gpio_resolve(pin, &ref);
    if (st != TFW_OK) {
        return st;
    }
    if (op != OW_READ) {
        wr = tfw_read_blob(r, len);
        if (!wr) {
            return TFW_ERR_BAD_ARGC;
        }
    }
    if (op == OW_WRITE) {
        return tfw_hal_ow_write(&ref, wr, len);
    }
    if (op == OW_READ) {
        st = tfw_hal_ow_read(&ref, rd, len);
    } else {
        /* After every check of the arguments: a refused command takes no pin.
         * The settings are the host's again, whatever a driver last set. */
        st = spi_start(g_spi ? g_spi : SPI_DEFAULTS);
        if (st == TFW_OK) {
            st = tfw_hal_spi_xfer(&ref, wr, rd, len);
        }
    }
    if (st != TFW_OK) {
        return st;
    }
    tfw_write_blob(w, rd, len);
    return TFW_OK;
}

tfw_status_t tfw_spi_cmd_xfer(tfw_reader_t *r, tfw_writer_t *w)
{
    return pin_xfer(SPI_XFER, r, w);
}

/* [mode:1][clkdiv:1][lsb_first:1] -- the three parameters tfw_hal_spi_init()
 * takes, all of which the host previously had no way to choose at all. mode
 * is CPOL:CPHA, 0-3; clkdiv is SPCR's raw SPR1:SPR0 field, 0-3; lsb_first is
 * a boolean. All three are checked here, once, rather than trusted to the
 * HAL: a mode or clkdiv past 3 would still fit in the register (the write
 * masks to two bits), silently selecting a DIFFERENT mode or divider than the
 * one asked for -- which is the same wrong-config-not-an-error failure this
 * command exists to close. */
tfw_status_t tfw_spi_cmd_config(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t mode      = tfw_read_u8(r);
    uint8_t clkdiv    = tfw_read_u8(r);
    uint8_t lsb_first = tfw_read_u8(r);

    (void)w;
    if (mode > 3u || clkdiv > 3u || lsb_first > 1u) {
        return TFW_ERR_RANGE;
    }
    return spi_start(SPI_SETTINGS(mode, clkdiv, lsb_first));
}

tfw_status_t tfw_ow_cmd_reset(tfw_reader_t *r, tfw_writer_t *w)
{
    tfw_pin_t    pin = tfw_read_u8(r);
    tfw_pinref_t ref;
    tfw_status_t st;
    uint8_t     presence = 0u;

    st = tfw_gpio_resolve(pin, &ref);
    if (st != TFW_OK) {
        return st;
    }
    st = tfw_hal_ow_reset(&ref, &presence);
    if (st != TFW_OK) {
        return st;
    }
    tfw_write_u8(w, presence);
    return TFW_OK;
}

tfw_status_t tfw_ow_cmd_write(tfw_reader_t *r, tfw_writer_t *w)
{
    return pin_xfer(OW_WRITE, r, w);
}

tfw_status_t tfw_ow_cmd_read(tfw_reader_t *r, tfw_writer_t *w)
{
    return pin_xfer(OW_READ, r, w);
}
