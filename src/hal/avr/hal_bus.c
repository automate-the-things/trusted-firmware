/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <avr/io.h>
#include <util/delay.h>
#include "tfw/hal.h"
#include "tfw/config.h"
#include "hal_pin.h"

/* Drive a line low: the latch first, so an input never drives high on the
 * way. */
static void line_low(const tfw_pinref_t *p)
{
    const uint16_t port = p->port;
    const uint8_t  mask = PIN_MASK(p);

    PORT_REG(port) = (uint8_t)(PORT_REG(port) & (uint8_t)~mask);
    DDR_REG(port) |= mask;
}

/* How many polls one TWI or SPI step gets before it is given up. At 100 kHz a
 * TWI byte takes about 90 us, so this is generous by orders of magnitude: it
 * is a bound, not a timing parameter. */
#define SPIN_LIMIT 60000u

/* Define name(): 1 once `bit` reads set in `reg`, 0 if it never does. The
 * bound is what keeps one bad peripheral from hanging the device: a bus held
 * low by a stuck slave never raises TWINT, and SPIF never rises on a shorted
 * clock line or with SPE clear. A macro, because `reg` has to be named at each
 * poll. */
#define SPIN_UNTIL(name, reg, bit)                               \
    static uint8_t name(void)                                    \
    {                                                            \
        for (uint16_t spin = 0u; spin < SPIN_LIMIT; spin++) {    \
            if ((reg) & _BV(bit)) {                              \
                return 1u;                                       \
            }                                                    \
        }                                                        \
        return 0u;                                               \
    }

SPIN_UNTIL(twi_done, TWCR, TWINT)
SPIN_UNTIL(spi_done, SPSR, SPIF)

/* ------------------------------------------------------------------- I2C */

tfw_status_t tfw_hal_i2c_init(uint32_t hz)
{
    uint32_t divisor;

    /*
     * TWBR is an 8-bit register and SCL = F_CPU / (16 + 2 * TWBR) at this
     * prescaler of 1, so not every hz the cap layer's TFW_I2C_HZ_MIN..MAX lets
     * through is one THIS BOARD can actually produce -- that interval is a
     * generic sanity check, and F_CPU is a per-board fact this file is one of
     * the few allowed to know.
     *
     * Both ends are checked rather than only clamped, because a value this
     * board cannot hit is not the same request as the nearest one it can:
     * silently substituting one would configure a DIFFERENT rate than the one
     * asked for, and on the low end that difference is not small. At 16 MHz,
     * 1 kHz -- inside the generic interval -- needs a divisor of 7992, which
     * does not fit a byte; truncated, it would run the bus at roughly 125 kHz.
     *
     * divisor is the CEILING of (F_CPU/hz - 16) / 2, computed by
     * cross-multiplying rather than dividing F_CPU by hz first. A caller's hz
     * rarely divides F_CPU evenly, and rounding that first division before
     * subtracting 16 and halving can round the FINAL clock UP past what was
     * asked for: 350 kHz at 16 MHz would give TWBR=14, which is 363 636 Hz.
     * The ceiling chooses the larger TWBR of the two candidates, which is the
     * SLOWER clock, so the real rate never exceeds the one asked for. */
    if (hz == 0uL) {
        return TFW_ERR_RANGE;
    }
    if (F_CPU <= 16uL * hz) {
        divisor = 0uL;                 /* at or past F_CPU/16, the fastest TWBR=0 gives */
    } else {
        uint32_t numer = F_CPU - 16uL * hz;
        uint32_t denom = 2uL * hz;
        divisor = (numer + denom - 1uL) / denom;
    }
    if (divisor > 255UL) {
        return TFW_ERR_RANGE;          /* below what an 8-bit TWBR can reach */
    }
    TWSR = 0u;                                   /* prescaler 1 */
    TWBR = (uint8_t)divisor;
    TWCR = (uint8_t)_BV(TWEN);
    return TFW_OK;
}

/* Start one bus step and wait for it to end. */
static tfw_status_t twi_step(uint8_t ctl)
{
    TWCR = (uint8_t)(_BV(TWINT) | _BV(TWEN) | ctl);
    return twi_done() ? TFW_OK : TFW_ERR_TIMEOUT;
}

static void twi_stop(void)
{
    TWCR = (uint8_t)(_BV(TWINT) | _BV(TWSTO) | _BV(TWEN));
}

/* Send one byte. Any status but `acked` means no device answered, which is a
 * NACK and not a timeout -- the distinction tells a host "nothing there" rather
 * than "the bus is broken". */
static tfw_status_t twi_send(uint8_t byte, uint8_t acked)
{
    tfw_status_t st;

    TWDR = byte;
    st = twi_step(0u);
    if (st == TFW_OK && (TWSR & 0xF8u) != acked) {
        twi_stop();
        st = TFW_ERR_NACK;
    }
    return st;
}

/* 0x18 = address+W acked, 0x40 = address+R acked, 0x28 = data acked. */
static tfw_status_t twi_start(uint8_t addr_rw, uint8_t acked)
{
    tfw_status_t st = twi_step((uint8_t)_BV(TWSTA));

    return (st == TFW_OK) ? twi_send(addr_rw, acked) : st;
}

tfw_status_t tfw_hal_i2c_xfer(uint8_t addr7, const uint8_t *wr, uint8_t wlen,
                            uint8_t *rd, uint8_t rlen)
{
    tfw_status_t st;
    uint8_t     i;

    if (wlen) {
        st = twi_start((uint8_t)(addr7 << 1), 0x18u);
        for (i = 0u; st == TFW_OK && i < wlen; i++) {
            st = twi_send(wr[i], 0x28u);
        }
        if (st != TFW_OK) { return st; }
    }
    if (rlen) {
        st = twi_start((uint8_t)((addr7 << 1) | 1u), 0x40u);
        if (st != TFW_OK) { return st; }
        for (i = 0u; i < rlen; i++) {
            /* ACK every byte but the last: the final NACK is how the slave is
             * told to stop driving the bus. */
            st = twi_step((i + 1u < rlen) ? (uint8_t)_BV(TWEA) : 0u);
            if (st != TFW_OK) { return st; }
            rd[i] = TWDR;
        }
    }
    twi_stop();
    return TFW_OK;
}

/* ------------------------------------------------------------------- SPI */

tfw_status_t tfw_hal_spi_init(uint8_t mode, uint8_t clkdiv, uint8_t lsb_first)
{
    /*
     * MOSI, SCK and SS as outputs. The bits come from the board, because they
     * differ by part: PB3, PB5 and PB2 on an ATmega328P, PB2, PB1 and PB0 on an
     * ATmega32U4.
     *
     * SS must be an output even when unused: leaving it an input and letting it
     * go low takes the SPI hardware out of master mode mid-transfer.
     *
     * DESELECTED FIRST, and that ordering is load-bearing. This runs at the
     * first use of SPI (tfw_bus_spi_take), before the first transfer asserts
     * any chip-select -- so if the hardware SS pin also happens to be a real
     * device's, as it usually is, PORTB's latch must already say
     * "high" before DDRB turns the pin into a driven output. Reversed, the
     * pin drives LOW for the instant between the two writes -- SS's reset
     * value is 0 -- which selects that device the moment DDRB takes effect,
     * with no transfer under way and no way for a host to have prevented it.
     * tfw_hal_spi_xfer's own per-transfer assert/deassert is unaffected: it
     * always ends by driving its caller's cs pin high again. */
    PORTB |= (uint8_t)_BV(TFW_SPI_BIT_SS);
    DDRB  |= (uint8_t)(_BV(TFW_SPI_BIT_MOSI) | _BV(TFW_SPI_BIT_SCK)
                      | _BV(TFW_SPI_BIT_SS));
    SPCR = (uint8_t)(_BV(SPE) | _BV(MSTR)
                     | (uint8_t)((mode & 0x03u) << CPHA)
                     | (uint8_t)(clkdiv & 0x03u)
                     | (uint8_t)(lsb_first ? _BV(DORD) : 0u));
    return TFW_OK;
}

tfw_status_t tfw_hal_spi_xfer(const tfw_pinref_t *cs, const uint8_t *wr,
                            uint8_t *rd, uint8_t len)
{
    tfw_status_t st = TFW_OK;
    uint8_t      i;

    line_low(cs);                                  /* assert */

    for (i = 0u; i < len; i++) {
        SPDR = wr[i];
        if (!spi_done()) {
            st = TFW_ERR_TIMEOUT;
            break;
        }
        rd[i] = SPDR;
    }

    /* Released even on the failure path: leaving CS asserted after giving up
     * would hold the device that was on the other end of it selected forever,
     * which is a second failure riding on the first. */
    PORT_REG(cs->port) |= PIN_MASK(cs);
    return st;
}

/* --------------------------------------------------------------- 1-Wire */
/*
 * Bit-banged, and the timings ARE the protocol -- which is the one place this
 * firmware is permitted to busy-wait.
 *
 * The bus is driven by pulling the line low and RELEASING it rather than
 * driving it high: it is open-drain with a pull-up, and driving high would
 * fight another device that is pulling low.
 */

/* An input, then its latch low, and the 9 us a released line has to rise: a pin
 * that came as a high output is never driven low on the way, and the part's own
 * pull-up cannot stand in for the bus's. With `read` it then samples
 * the line, and returns nonzero when it is high. */
static uint8_t ow_release(const tfw_pinref_t *p, uint8_t read)
{
    const uint16_t port = p->port;
    const uint8_t  keep = (uint8_t)~PIN_MASK(p);

    DDR_REG(port)  &= keep;
    PORT_REG(port) &= keep;
    _delay_us(9);
    return read ? (uint8_t)(PIN_REG(port) & (uint8_t)~keep) : 0u;
}

tfw_status_t tfw_hal_ow_reset(const tfw_pinref_t *p, uint8_t *out_presence)
{
    uint8_t presence = 0u;

    /* A line still low after the rise time a read slot allows is held
     * down or has no pull-up, and its low is nobody's answer. */
    if (ow_release(p, 1u)) {
        line_low(p);
        _delay_us(480);
        (void)ow_release(p, 0u);
        _delay_us(52);
        /* A device answers by pulling the line low; the line reading HIGH here
         * means nobody is there. Releasing it again changes nothing on the wire
         * and samples it 70 us after the pulse. */
        presence = (uint8_t)(ow_release(p, 1u) == 0u);
        _delay_us(410);
    }
    *out_presence = presence;
    return TFW_OK;
}

/* Eight slots, LSB first: each sends the low bit of v and, for a read, takes
 * the level sampled 15 us in at the top. A read sends 1s, so one loop gives the
 * three slots of the protocol: 6 us low and 64 us released for a 1 and for a
 * read, 60 us low and 10 us released for a 0. A write never samples. */
static uint8_t ow_byte(const tfw_pinref_t *p, uint8_t v, uint8_t read)
{
    for (uint8_t b = 0u; b < 8u; b++) {
        uint8_t bit = (uint8_t)(v & 1u);

        v = (uint8_t)(v >> 1);
        line_low(p);
        if (!bit) { _delay_us(54); }
        _delay_us(6);
        if (ow_release(p, read)) { v |= 0x80u; }
        if (bit) { _delay_us(54); }
        _delay_us(1);
    }
    return v;
}

tfw_status_t tfw_hal_ow_write(const tfw_pinref_t *p, const uint8_t *buf, uint8_t len)
{
    for (uint8_t i = 0u; i < len; i++) {
        (void)ow_byte(p, buf[i], 0u);
    }
    return TFW_OK;
}

tfw_status_t tfw_hal_ow_read(const tfw_pinref_t *p, uint8_t *buf, uint8_t len)
{
    for (uint8_t i = 0u; i < len; i++) {
        buf[i] = ow_byte(p, 0xFFu, 1u);
    }
    return TFW_OK;
}
