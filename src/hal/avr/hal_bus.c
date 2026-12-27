/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <avr/io.h>
#include <util/delay.h>
#include "tfw/hal.h"
#include "tfw/config.h"

#define PIN_REG(port)  _SFR_MEM8(port)
#define DDR_REG(port)  _SFR_MEM8((port) + 1u)
#define PORT_REG(port) _SFR_MEM8((port) + 2u)
#define PIN_MASK(p) ((uint8_t)(1u << (p)->bit))

/* Drive a line low: the latch first, so an input never drives high on the
 * way. */
static void line_low(const tfw_pinref_t *p)
{
    const uint16_t port = p->port;
    const uint8_t  mask = PIN_MASK(p);

    PORT_REG(port) = (uint8_t)(PORT_REG(port) & (uint8_t)~mask);
    DDR_REG(port) |= mask;
}

/* ------------------------------------------------------------------- I2C */

/* How long to wait for one TWI state transition before giving up. At 100 kHz a
 * byte takes about 90 us, so this is generous by orders of magnitude -- it is a
 * bound, not a timing parameter. */
#define TWI_SPIN_LIMIT 60000u

static uint8_t twi_wait(void)
{
    /* BOUNDED, and that is the whole point. A bus held low by a stuck slave
     * never raises TWINT, and an unbounded wait here would hang the entire
     * device on one bad peripheral -- the failure mode where a five-dollar
     * sensor takes the controller down with it and the symptom is a board that
     * stopped answering for no visible reason.
     *
     * Written as an explicit limit rather than relying on a uint16_t wrapping
     * to zero: the wrap works, and nobody reading it a year from now would be
     * sure it was deliberate. */
    for (uint16_t spin = 0u; spin < TWI_SPIN_LIMIT; spin++) {
        if (TWCR & _BV(TWINT)) {
            return 1u;
        }
    }
    return 0u;
}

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
     * asking for 1 kHz -- inside the generic interval -- computes a divisor
     * of 7992, which does not fit a byte; truncating it (as this function did
     * before this check existed) silently produced roughly 125 kHz, 125 times
     * the requested rate, with no error and nothing to show for it until a
     * sensor timed on that clock behaved as though its datasheet were wrong.
     *
     * divisor is the CEILING of (F_CPU/hz - 16) / 2, computed by
     * cross-multiplying rather than dividing F_CPU by hz first. A caller's hz
     * rarely divides F_CPU evenly, and rounding that first division before
     * subtracting 16 and halving can round the FINAL clock UP past what was
     * asked for -- 350 kHz at 16 MHz used to compute TWBR=14, which is
     * actually 363 636 Hz, faster than requested and past what a peripheral
     * rated for exactly 350 kHz is specified to tolerate. The ceiling always
     * chooses the larger TWBR of the two candidates, which is the SLOWER
     * actual clock, so the real rate never exceeds the one asked for. */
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
    return twi_wait() ? TFW_OK : TFW_ERR_TIMEOUT;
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

/* Mirrors TWI_SPIN_LIMIT above, for the same reason: generous by orders of
 * magnitude against a real transfer, so it is a BOUND rather than a timing
 * parameter, and it is what turns a clock that never toggles -- a shorted
 * line, a slave holding MISO, SPE cleared because nothing ever called
 * tfw_hal_spi_init() -- into TFW_ERR_TIMEOUT instead of a device that never
 * answers another command again. */
#define SPI_SPIN_LIMIT 60000u

static uint8_t spi_wait(void)
{
    for (uint16_t spin = 0u; spin < SPI_SPIN_LIMIT; spin++) {
        if (SPSR & _BV(SPIF)) {
            return 1u;
        }
    }
    return 0u;
}

tfw_status_t tfw_hal_spi_init(uint8_t mode, uint8_t clkdiv, uint8_t lsb_first)
{
    /*
     * MOSI, SCK and SS as outputs -- and the bits come from the board, not from
     * three literals. They were 3, 5 and 2 here, which is a 328P fact: on an
     * ATmega32U4 the SPI pins are PB2, PB1 and PB0, so the literal set the
     * direction of three unrelated pins and left the real SPI lines as inputs.
     * That compiles, links and runs; the symptom is SPI that does not work,
     * with nothing pointing at this line. The same defect had already been
     * found once in the tone path and fixed there, and this call site was
     * missed -- which is the argument for the board owning every pin fact
     * rather than most of them.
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

/*
 * A KNOWN GAP, NOT ADDRESSED HERE: nothing reserves I2C's SDA and SCL, so
 * PIN_MODE and DIGITAL_WRITE reach them as ordinary GPIO while the TWI
 * peripheral is on. SPI's pins are held from its first use (src/caps/bus.c).
 */

tfw_status_t tfw_hal_spi_xfer(const tfw_pinref_t *cs, const uint8_t *wr,
                            uint8_t *rd, uint8_t len)
{
    tfw_status_t st = TFW_OK;
    uint8_t      i;

    line_low(cs);                                  /* assert */

    for (i = 0u; i < len; i++) {
        SPDR = wr[i];
        if (!spi_wait()) {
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

static void ow_release(const tfw_pinref_t *p)
{
    const uint16_t port = p->port;
    const uint8_t  mask = PIN_MASK(p);

    DDR_REG(port) = (uint8_t)(DDR_REG(port) & (uint8_t)~mask);
}

static uint8_t ow_level(const tfw_pinref_t *p)
{
    return (uint8_t)((PIN_REG(p->port) & PIN_MASK(p)) != 0u);
}

tfw_status_t tfw_hal_ow_reset(const tfw_pinref_t *p, uint8_t *out_presence)
{
    line_low(p);
    _delay_us(480);
    ow_release(p);
    _delay_us(70);
    /* A device answers by pulling the line low; the line reading HIGH here
     * means nobody is there. */
    *out_presence = (uint8_t)(ow_level(p) == 0u);
    _delay_us(410);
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
        ow_release(p);
        _delay_us(9);
        if (read && ow_level(p)) { v |= 0x80u; }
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
