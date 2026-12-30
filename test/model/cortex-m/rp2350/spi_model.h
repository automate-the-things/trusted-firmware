/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * A register model of the RP2350's SPI0 (an Arm PL022) with one device on the
 * bus, for test_rp2350_spi.c. spi_model.c defines the register hook the
 * stand-in cm_regs.h (boot/hal/cortex-m/test/) sends every register access
 * to; the test sets the device and the faults up in rp_spi and reads back what
 * reached the wire.
 */
#ifndef RP2350_SPI_MODEL_H
#define RP2350_SPI_MODEL_H

#include <stdint.h>

#define RP_SPI_OTHER_MAX 64u
#define RP_SPI_FIFO      8u

struct rp2350_spi_model {
    /* RESETS and SPI0 */
    uint32_t reset;            /* RESETS.RESET: a set bit holds its block */
    uint8_t  waking;           /* RESET_DONE reads until SPI0 is out of reset */
    uint32_t cr0, cr1, cpsr;
    uint8_t  busy;             /* SSPSR reads until the frame is over */
    uint8_t  shifting;
    uint8_t  rx[RP_SPI_FIFO];
    uint8_t  rx_n;
    /* SIO */
    uint32_t out, oe;
    /* the device: its select's GPIO, and its answer to a byte, given while
     * the select is low. With no function it answers the complement. */
    uint8_t  cs_gpio;
    uint8_t  (*device)(uint8_t mosi);
    uint8_t  cs_level;
    /* faults */
    uint8_t  stuck_in_reset;   /* RESET_DONE never shows SPI0 */
    uint8_t  stalled;          /* a frame never completes */
    /* what happened */
    unsigned accesses;
    unsigned polls;            /* status reads since the last write */
    unsigned in_reset;         /* accesses to SPI0 while it was in reset */
    unsigned cfg_while_enabled;
    unsigned own_pulses;       /* frames SPI0 framed on GPIO17 itself */
    unsigned cut_short;        /* the select rose inside a frame */
    char     log[256];
    /* every other address: stored */
    uint32_t oaddr[RP_SPI_OTHER_MAX], oval[RP_SPI_OTHER_MAX];
    unsigned on;
};

extern struct rp2350_spi_model rp_spi;

/* The part out of reset: every block held in reset, the four pins at their
 * pads' and functions' reset values, the device on GPIO17. */
void rp_spi_reset(void);

/* Lets the last register access take effect. */
void rp_spi_settle(void);

/* The wire so far: [ for the select going low, each byte sent, ] for it going
 * high. A byte sent on pins that are not SPI0's does not show. */
const char *rp_spi_log(void);

/* The value last written to addr outside SPI0, RESETS and SIO. */
uint32_t *rp_spi_other(uint32_t addr);

/* clk_peri cycles in one bit: CPSDVSR * (1 + SCR), §12.3.4.6.1. */
uint32_t rp_spi_divider(void);

#endif /* RP2350_SPI_MODEL_H */
