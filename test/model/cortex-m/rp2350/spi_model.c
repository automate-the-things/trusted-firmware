/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The RP2350 SPI0 register model test_rp2350_spi.c runs the SPI master over.
 * The stand-in cm_regs.h (boot/hal/cortex-m/test/) sends every TFW_CM_REG to
 * tfw_cm_model_reg below. The addresses and bits are literals from the
 * datasheet ([RP-DS] release 8), not soc_regs.h's names, so a wrong constant
 * there fails a test here.
 *
 *   RESETS   §7.5.3 tables 566-567: SPI0 is bit 18
 *   SPI0     §12.3.5 tables 1152-1157
 *   SIO      GPIO_OUT and GPIO_OE through their set and clear registers
 *   the pins IO_BANK0's CTRL and PADS_BANK0's register of GPIO16 to GPIO19
 *
 * A frame takes a few status reads: the byte is in the receive FIFO one read
 * before BSY clears, as the last clock edge comes after the last sample. In
 * mode 0 the block raises its own select between frames (§12.3.4.10), which
 * own_pulses counts when GPIO17 carries it.
 *
 * Accesses settle one behind, as in i2c_model.c: an access is a write if the
 * cell changed, a read otherwise. SSPDR presents bit 31, which no write uses,
 * and a set or clear register presents 0.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "cm_regs.h"
#include "spi_model.h"

#define SPI_BASE     0x40080000u
#define RESET_SET    0x40022000u
#define RESET_CLR    0x40023000u
#define RESET_DONE   0x40020008u
#define SIO_OUT_SET  0xD0000018u
#define SIO_OUT_CLR  0xD0000020u
#define SIO_OE_SET   0xD0000038u
#define SIO_OE_CLR   0xD0000040u
#define IO_CTRL(n)   (0x40028004u + 8u * (n))
#define PAD(n)       (0x40038004u + 4u * (n))

#define RESET_SPI0   (1u << 18)
#define FUNC_SPI     1u
#define FUNC_SIO     5u
#define PAD_ISO      0x100u
#define PAD_OD       0x080u
#define PAD_IE       0x040u
#define CR1_SSE      (1u << 1)

#define RD_MARK      0x80000000u
/* Status reads with nothing written between them: past this the driver is in
 * a wait with no bound. */
#define POLLS_MAX    20000u

struct rp2350_spi_model rp_spi;

static uint32_t pending_addr;
static uint8_t  pending;
static uint32_t presented;
static uint32_t cell;

static void logf_(const char *s)
{
    size_t n = strlen(rp_spi.log);

    snprintf(rp_spi.log + n, sizeof rp_spi.log - n, "%s%s", n != 0u ? " " : "", s);
}

static uint32_t *other(uint32_t addr)
{
    unsigned i;

    for (i = 0u; i < rp_spi.on; i++) {
        if (rp_spi.oaddr[i] == addr) {
            return &rp_spi.oval[i];
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(rp_spi.on < RP_SPI_OTHER_MAX, "model: too many addresses");
    rp_spi.oaddr[rp_spi.on] = addr;
    rp_spi.oval[rp_spi.on]  = 0u;
    return &rp_spi.oval[rp_spi.on++];
}

static uint32_t func(uint8_t gpio)
{
    return *other(IO_CTRL((uint32_t)gpio)) & 0x1Fu;
}

/* GPIOn carries SPI0's signal, through a pad that lets it. */
static uint8_t routed(uint8_t gpio, uint32_t pad_set, uint32_t pad_clear)
{
    uint32_t pad = *other(PAD((uint32_t)gpio));

    return (uint8_t)(func(gpio) == FUNC_SPI && (pad & pad_set) == pad_set &&
                     (pad & pad_clear) == 0u);
}

/* The device's select: high unless SIO drives it low. SPI0's own select, idle,
 * is high too (§12.3.4.10). */
static void look_at_select(void)
{
    uint32_t bit   = 1u << rp_spi.cs_gpio;
    uint8_t  level = (uint8_t)!(func(rp_spi.cs_gpio) == FUNC_SIO &&
                                (rp_spi.oe & bit) != 0u && (rp_spi.out & bit) == 0u);

    if (level == rp_spi.cs_level) {
        return;
    }
    rp_spi.cs_level = level;
    if (level && rp_spi.busy != 0u) {
        rp_spi.cut_short++;
    }
    logf_(level ? "]" : "[");
}

static uint8_t out_of_reset(void)
{
    return (uint8_t)((rp_spi.reset & RESET_SPI0) == 0u && rp_spi.waking == 0u);
}

/* The bit clock has stopped at the last sample: the byte is received. */
static void received(void)
{
    uint8_t in = 0xFFu;
    char    byte[4];

    if (routed(18u, 0u, PAD_ISO | PAD_OD) && routed(19u, 0u, PAD_ISO | PAD_OD)) {
        snprintf(byte, sizeof byte, "%02X", rp_spi.shifting);
        logf_(byte);
        if (rp_spi.cs_level == 0u) {
            in = rp_spi.device != NULL ? rp_spi.device(rp_spi.shifting)
                                       : (uint8_t)~rp_spi.shifting;
        }
    }
    if (func(17u) == FUNC_SPI) {
        rp_spi.own_pulses++;
    }
    if (!routed(16u, PAD_IE, PAD_ISO)) {
        in = 0u;
    }
    if (rp_spi.rx_n < RP_SPI_FIFO) {
        rp_spi.rx[rp_spi.rx_n++] = in;
    }
}

static uint32_t status(void)
{
    if (rp_spi.busy != 0u && !rp_spi.stalled) {
        rp_spi.busy--;
        if (rp_spi.busy == 1u) {
            received();
        }
    }
    return 0x3u | (rp_spi.rx_n != 0u ? 0x4u : 0u) | (rp_spi.busy != 0u ? 0x10u : 0u);
}

static void polled(void)
{
    rp_spi.polls++;
    TEST_ASSERT_TRUE_MESSAGE(rp_spi.polls < POLLS_MAX, "model: a wait without a bound");
}

static uint32_t view(uint32_t a)
{
    if (a == RESET_DONE) {
        polled();
        if (rp_spi.waking != 0u && !rp_spi.stuck_in_reset) {
            rp_spi.waking--;
        }
        return ~rp_spi.reset & (rp_spi.waking != 0u ? ~RESET_SPI0 : 0xFFFFFFFFu);
    }
    if (a == RESET_SET || a == RESET_CLR || a == SIO_OUT_SET || a == SIO_OUT_CLR ||
        a == SIO_OE_SET || a == SIO_OE_CLR) {
        return 0u;
    }
    if (a < SPI_BASE || a >= SPI_BASE + 0x1000u) {
        return *other(a);
    }
    if (!out_of_reset()) {
        rp_spi.in_reset++;
    }
    switch (a - SPI_BASE) {
    case 0x000u: return rp_spi.cr0;
    case 0x004u: return rp_spi.cr1;
    case 0x008u: return (rp_spi.rx_n != 0u ? rp_spi.rx[0] : 0u) | RD_MARK;
    case 0x00Cu: polled(); return status();
    case 0x010u: return rp_spi.cpsr;
    default:
        TEST_FAIL_MESSAGE("model: unmodelled SPI register");
        return 0u;
    }
}

static void on_read(uint32_t a)
{
    if (a == SPI_BASE + 0x008u && rp_spi.rx_n != 0u) {
        memmove(rp_spi.rx, rp_spi.rx + 1, (size_t)(rp_spi.rx_n - 1u));
        rp_spi.rx_n--;
    }
}

static void hold_in_reset(void)
{
    rp_spi.cr0  = 0u;
    rp_spi.cr1  = 0u;
    rp_spi.cpsr = 0u;
    rp_spi.busy = 0u;
    rp_spi.rx_n = 0u;
}

static void cfg(uint32_t *r, uint32_t v)
{
    if ((rp_spi.cr1 & CR1_SSE) != 0u) {
        rp_spi.cfg_while_enabled++;
    }
    *r = v;
}

static void on_write(uint32_t a, uint32_t v)
{
    rp_spi.polls = 0u;
    switch (a) {
    case RESET_SET:
        rp_spi.reset |= v;
        if ((v & RESET_SPI0) != 0u) {
            hold_in_reset();
        }
        return;
    case RESET_CLR:
        if ((rp_spi.reset & v & RESET_SPI0) != 0u) {
            rp_spi.waking = 2u;
        }
        rp_spi.reset &= ~v;
        return;
    case SIO_OUT_SET: rp_spi.out |= v;  look_at_select(); return;
    case SIO_OUT_CLR: rp_spi.out &= ~v; look_at_select(); return;
    case SIO_OE_SET:  rp_spi.oe |= v;   look_at_select(); return;
    case SIO_OE_CLR:  rp_spi.oe &= ~v;  look_at_select(); return;
    default: break;
    }
    if (a < SPI_BASE || a >= SPI_BASE + 0x1000u) {
        *other(a) = v;
        look_at_select();
        return;
    }
    if (!out_of_reset()) {
        return;
    }
    switch (a - SPI_BASE) {
    case 0x000u: cfg(&rp_spi.cr0, v); break;
    case 0x004u: rp_spi.cr1 = v; break;
    case 0x008u:
        if ((rp_spi.cr1 & CR1_SSE) != 0u) {
            /* A frame whose byte is in may still be at its last clock edge. */
            TEST_ASSERT_TRUE_MESSAGE(rp_spi.busy <= 1u, "model: one frame at a time");
            rp_spi.shifting = (uint8_t)v;
            rp_spi.busy     = 3u;
        }
        break;
    case 0x010u: cfg(&rp_spi.cpsr, v & 0xFEu); break;
    default:
        TEST_FAIL_MESSAGE("model: write to a read-only or unmodelled SPI register");
    }
}

static void settle(void)
{
    if (!pending) {
        return;
    }
    pending = 0u;
    if (cell != presented) {
        on_write(pending_addr, cell);
    } else {
        on_read(pending_addr);
    }
}

volatile uint32_t *tfw_cm_model_reg(uint32_t addr)
{
    settle();
    rp_spi.accesses++;
    presented    = view(addr);
    cell         = presented;
    pending_addr = addr;
    pending      = 1u;
    return &cell;
}

void rp_spi_reset(void)
{
    uint32_t n;

    memset(&rp_spi, 0, sizeof rp_spi);
    pending = 0u;
    rp_spi.reset    = 0x1FFFFFFFu;      /* table 567: every block held */
    rp_spi.cs_gpio  = 17u;
    rp_spi.cs_level = 1u;
    for (n = 0u; n < 30u; n++) {
        *other(IO_CTRL(n)) = 0x1Fu;     /* no function */
    }
    for (n = 16u; n < 20u; n++) {
        *other(PAD(n)) = 0x116u;        /* isolated, input off, pulled down */
    }
}

void rp_spi_settle(void)
{
    settle();
}

const char *rp_spi_log(void)
{
    settle();
    return rp_spi.log;
}

uint32_t *rp_spi_other(uint32_t addr)
{
    return other(addr);
}

uint32_t rp_spi_divider(void)
{
    return rp_spi.cpsr * (1u + ((rp_spi.cr0 >> 8) & 0xFFu));
}
