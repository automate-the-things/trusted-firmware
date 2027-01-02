/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The RP2350's SPI master on SPI0, a polled Arm PrimeCell SSP (PL022): SCK on
 * GPIO18, MOSI (SPI0 TX) on GPIO19, MISO (SPI0 RX) on GPIO16 and the select on
 * GPIO17. The Ethernet rows link this file beside hal_bus.c and set
 * TFW_CM_SPI (boards/rp2350-pico2w/profile.mk); without the switch it is empty
 * and hal_bus.c refuses SPI. Registers and
 * bits are soc_regs.h's, each cited to [RP-DS] release 8 §12.3; the divisor
 * arithmetic is soc_calc.h's. test_rp2350_spi.c runs this file over a register
 * model.
 *
 * The select is a GPIO that tfw_hal_spi_xfer drives, not SPI0's own: in mode 0
 * the block raises its select between two frames (§12.3.4.10), and a
 * W5x00 or an SPI flash ends its command there. Init gives GPIO17 to SPI0,
 * whose idle select is high; a transfer takes it back before its first frame.
 *
 *   TFW_ERR_BAD_PIN  the select is not a GPIO of this package, or is SPI0's
 *                    MISO, SCK or MOSI;
 *   TFW_ERR_BAD_STATE a transfer with no init that succeeded since the last
 *                    reset or timeout: SPI0 may be held in reset, or keep a
 *                    late byte for the next reader. No register is touched;
 *   TFW_ERR_TIMEOUT  SPI0 did not leave reset, or a frame did not end, within
 *                    TFW_RP_SPI_POLLS reads. The select is high again. The
 *                    frame may still be under way: the next init resets SPI0.
 *
 * Not run on a board: built and host-tested only (docs/boards/rp2350-pico2w.md).
 */
#include <stdint.h>

#include "tfw/hal.h"
#include "tfw/config.h"
#include "soc_regs.h"
#include "soc_calc.h"

#ifdef TFW_CM_SPI

/* Status reads one wait may take before it gives up. A frame at the slowest
 * clkdiv is 8 * 128 clk_peri cycles, and clk_peri is clk_sys, so this is at
 * least 19 of them. */
#ifndef TFW_RP_SPI_POLLS
#define TFW_RP_SPI_POLLS 20000uL
#endif

static uint8_t s_lsb_first;

/* 1 from an init that succeeded until the next init or timeout. */
static uint8_t s_ready;

/* Waits until the SSPSR bits of mask read as want. */
static uint8_t wait_sr(uint32_t mask, uint32_t want)
{
    uint32_t n;

    for (n = 0u; n < TFW_RP_SPI_POLLS; n++) {
        if ((TFW_RP_SPI0_SR & mask) == want) {
            return 1u;
        }
    }
    return 0u;
}

/* The PL022 shifts the most significant bit first only. */
static uint8_t wire_order(uint8_t b)
{
    uint32_t r = 0u;
    uint32_t i;

    if (!s_lsb_first) {
        return b;
    }
    for (i = 0u; i < 8u; i++) {
        r = (r << 1) | (((uint32_t)b >> i) & 1u);
    }
    return (uint8_t)r;
}

/* A GPIO output at high, set before the pin drives. */
static tfw_status_t select_high(const tfw_pinref_t *p)
{
    tfw_status_t st = tfw_hal_gpio_write(p, 1u);

    return st == TFW_OK ? tfw_hal_gpio_mode(p, TFW_PIN_OUTPUT) : st;
}

/* clkdiv 0 to 3 is the AVR's SPR1:SPR0: the clock over 4, 16, 64 and 128. */
tfw_status_t tfw_hal_spi_init(uint8_t mode, uint8_t clkdiv, uint8_t lsb_first)
{
    static const uint8_t k_shift[4] = { 2u, 4u, 6u, 7u };
    uint32_t cpsr;
    uint32_t scr;
    uint32_t n;

    s_ready = 0u;
    if (!tfw_rp_spi_divisors((uint32_t)TFW_CM_CPU_HZ,
                             (uint32_t)TFW_CM_CPU_HZ >> k_shift[clkdiv & 3u],
                             &cpsr, &scr)) {
        return TFW_ERR_RANGE;
    }
    s_lsb_first = lsb_first;

    /* The reset also ends a frame a timeout left and empties the FIFOs. */
    TFW_RP_SET(TFW_RP_RESETS_RESET) = TFW_RP_RESET_SPI0;
    TFW_RP_CLR(TFW_RP_RESETS_RESET) = TFW_RP_RESET_SPI0;
    for (n = 0u; (TFW_RP_RESETS_DONE & TFW_RP_RESET_SPI0) == 0u; n++) {
        if (n >= TFW_RP_SPI_POLLS) {
            return TFW_ERR_TIMEOUT;
        }
    }

    /* §12.3.4.2: set up while SSE is clear, as the reset leaves it. */
    TFW_RP_SPI0_CPSR = cpsr;
    TFW_RP_SPI0_CR0  = (scr << TFW_RP_SPI_CR0_SCR_SHIFT) | TFW_RP_SPI_CR0_DSS_8 |
                       ((mode & 1u) != 0u ? TFW_RP_SPI_CR0_SPH : 0u) |
                       ((mode & 2u) != 0u ? TFW_RP_SPI_CR0_SPO : 0u);
    TFW_RP_SPI0_CR1  = TFW_RP_SPI_CR1_SSE;

    for (n = TFW_RP_SPI0_RX_GPIO; n <= TFW_RP_SPI0_TX_GPIO; n++) {
        TFW_CM_REG(TFW_RP_PADS_GPIO(n)) = tfw_rp_pad_value(0u);
        TFW_RP_IO_CTRL(n) = TFW_RP_FUNC_SPI;
    }
    s_ready = 1u;
    return TFW_OK;
}

/* One frame in flight at a time, so rd may be wr. */
tfw_status_t tfw_hal_spi_xfer(const tfw_pinref_t *cs, const uint8_t *wr,
                            uint8_t *rd, uint8_t len)
{
    static const tfw_pinref_t k_csn = { .port = 0u, .bit = TFW_RP_SPI0_CSN_GPIO };
    tfw_status_t st;
    uint8_t i;

    if (!s_ready) {
        return TFW_ERR_BAD_STATE;
    }
    /* SPI0's pins are consecutive: RX, CSn, SCK, TX. */
    if (cs->bit >= TFW_RP_SPI0_RX_GPIO && cs->bit <= TFW_RP_SPI0_TX_GPIO &&
        cs->bit != TFW_RP_SPI0_CSN_GPIO) {
        return TFW_ERR_BAD_PIN;
    }
    st = select_high(cs);
    if (st != TFW_OK) {
        return st;
    }
    /* Off SPI0's own select, for a transfer whose select is another GPIO. */
    (void)select_high(&k_csn);

    (void)tfw_hal_gpio_write(cs, 0u);
    for (i = 0u; i < len && st == TFW_OK; i++) {
        TFW_RP_SPI0_DR = wire_order(wr[i]);
        if (wait_sr(TFW_RP_SPI_SR_RNE, TFW_RP_SPI_SR_RNE)) {
            rd[i] = wire_order((uint8_t)TFW_RP_SPI0_DR);
        } else {
            st = TFW_ERR_TIMEOUT;
        }
    }
    /* The byte is in before the last clock edge: the select waits for BSY. */
    if (st == TFW_OK && !wait_sr(TFW_RP_SPI_SR_BSY, 0u)) {
        st = TFW_ERR_TIMEOUT;
    }
    (void)tfw_hal_gpio_write(cs, 1u);
    s_ready = (uint8_t)(st == TFW_OK);
    return st;
}

#endif /* TFW_CM_SPI */
