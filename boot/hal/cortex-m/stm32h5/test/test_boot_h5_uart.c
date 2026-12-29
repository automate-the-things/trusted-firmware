/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw-boot's STM32H5 UART (boot/hal/cortex-m/stm32h5/boot_uart.c) under the
 * STM32H573I-DK's profile, over the register file the application's UART
 * suite uses (test/model/cortex-m/regfile_model.c): every word zero until
 * written, as the part's registers reset. The suite sits beside the SoC's
 * sources because it names the SoC's registers (lint-arch-leak).
 *
 * mk/boot.mk builds it a second time under the NUCLEO-H563ZI's profile, as
 * test_boot_h5_uart_usart3, which runs the case of the board's console alone.
 */
/* sigaction and setitimer. */
#define _GNU_SOURCE
#include <signal.h>
#include <sys/time.h>
#include <stdint.h>

#include "unity.h"
#include "tfw/config.h"
#include "regfile_model.h"
#include "../../../../boot_hal.h"
#include "../../boot_soc.h"
#include "stm32h5/soc_regs.h"
#include "stm32h5/h5_calc.h"

#define VCP_BANK tfw_h5_gpio_base(TFW_H5_GPIOA_BASE, TFW_H5_GPIO_STRIDE, TFW_H5_VCP_BANK)

static uint32_t mode_of(uint32_t pin)
{
    return (TFW_H5_GPIO_MODER(VCP_BANK) >> (2u * pin)) & 0x3u;
}

static uint32_t af_of(uint32_t pin)
{
    return (TFW_H5_GPIO_AFRH(VCP_BANK) >> (4u * (pin & 7u))) & 0xFu;
}

void setUp(void)
{
    regfile_model_reset();
}

void tearDown(void)
{
}

/* A baud whose divisor works out 0 (here 0 itself) leaves every register as
 * reset: no clock, no pin, no USART. */
static void test_a_zero_divisor_writes_nothing(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr((uint32_t)TFW_CM_CPU_HZ, 0u));
    tfw_boot_uart_init(0u);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_RCC_AHB2ENR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_GPIO_AFRH(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
}

/* A non-zero baud whose divisor falls below the USART's minimum of 16
 * (CPU/8 gives 8) is refused the same way: nothing is enabled or written. */
static void test_a_baud_too_fast_for_the_divisor_writes_nothing(void)
{
    uint32_t baud = (uint32_t)TFW_CM_CPU_HZ / 8u;

    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr((uint32_t)TFW_CM_CPU_HZ, baud));
    tfw_boot_uart_init(baud);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_RCC_AHB2ENR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_GPIO_AFRH(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
}

/* Init clocks GPIOA and USART1, writes the divisor, and enables the USART
 * with its receiver and transmitter and nothing else: no interrupt. */
static void test_init_sets_cr1_and_brr(void)
{
    tfw_boot_uart_init(115200u);
    TEST_ASSERT_EQUAL_HEX32(1u << TFW_H5_VCP_BANK, TFW_H5_RCC_AHB2ENR);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_RCC_APB2ENR_USART1EN, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(tfw_h5_usart_brr((uint32_t)TFW_CM_CPU_HZ, 115200u), TFW_H5_USART_BRR);
    TEST_ASSERT_NOT_EQUAL(0u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE | TFW_H5_USART_CR1_TE,
                            TFW_H5_USART_CR1);
}

/* PA9 (TX) and PA10 (RX) go to alternate function 7; their neighbours stay
 * as reset. */
static void test_init_puts_the_pins_on_their_alternate_function(void)
{
    tfw_boot_uart_init(115200u);
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_MODE_AF, mode_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_MODE_AF, mode_of(TFW_H5_VCP_RX_PIN));
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_VCP_AF, af_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_VCP_AF, af_of(TFW_H5_VCP_RX_PIN));
    TEST_ASSERT_EQUAL_UINT32(0u, mode_of(8u));
    TEST_ASSERT_EQUAL_UINT32(0u, mode_of(11u));
    TEST_ASSERT_EQUAL_UINT32(0u, af_of(8u));
    TEST_ASSERT_EQUAL_UINT32(0u, af_of(11u));
}

/* An overrun with no byte waiting: rx clears it, so reception goes on, and
 * reports nothing, leaving the caller's byte alone. */
static void test_rx_clears_an_overrun_and_returns_0_with_no_byte(void)
{
    uint8_t b = 0x5Au;

    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_ORE;
    TFW_H5_USART_RDR = 0xA5u;
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_boot_uart_rx(&b));
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_ICR_ORECF, TFW_H5_USART_ICR);
    TEST_ASSERT_EQUAL_HEX8(0x5Au, b);
}

/* With a byte waiting it is RDR's; no overrun means no ICR write. */
static void test_rx_takes_rdr_with_rxne_set(void)
{
    uint8_t b = 0u;

    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_RXNE;
    TFW_H5_USART_RDR = 0xA5u;
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_uart_rx(&b));
    TEST_ASSERT_EQUAL_HEX8(0xA5u, b);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_ICR);
}

/* ORE and RXNE together: the overrun is cleared and the byte waiting in RDR
 * is still taken, not dropped. */
static void test_rx_takes_the_byte_beside_an_overrun_and_clears_ore(void)
{
    uint8_t b = 0u;

    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_ORE | TFW_H5_USART_ISR_RXNE;
    TFW_H5_USART_RDR = 0xA5u;
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_uart_rx(&b));
    TEST_ASSERT_EQUAL_HEX8(0xA5u, b);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_ICR_ORECF, TFW_H5_USART_ICR);
}

/* An idle transmitter keeps TXE and TC set, so a byte arriving reads
 * ISR as 0xE0: rx must test RXNE alone, not the whole register. */
static void test_rx_takes_rdr_with_the_idle_flags_set(void)
{
    uint8_t b = 0u;

    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE | TFW_H5_USART_ISR_TC |
                       TFW_H5_USART_ISR_RXNE;
    TFW_H5_USART_RDR = 0xA5u;
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_uart_rx(&b));
    TEST_ASSERT_EQUAL_HEX8(0xA5u, b);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_ICR);
}

/* An overrun that comes with a byte (and the idle TX flags) is cleared,
 * and the byte waiting in RDR is still returned. */
static void test_rx_clears_an_overrun_and_takes_the_byte_waiting(void)
{
    uint8_t b = 0u;

    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE | TFW_H5_USART_ISR_TC |
                       TFW_H5_USART_ISR_RXNE | TFW_H5_USART_ISR_ORE;
    TFW_H5_USART_RDR = 0x3Cu;
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_uart_rx(&b));
    TEST_ASSERT_EQUAL_HEX8(0x3Cu, b);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_ICR_ORECF, TFW_H5_USART_ICR);
}

/* A UART init left off (TE clear) stores nothing, even with TXE set. */
static void test_tx_stores_nothing_while_te_is_clear(void)
{
    tfw_boot_uart_init(0u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE;
    tfw_boot_uart_tx(0xA5u);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_TDR);
}

/* Enabled and with TXE set, the byte goes to TDR. */
static void test_tx_writes_tdr_once_enabled(void)
{
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE;
    tfw_boot_uart_tx(0xA5u);
    TEST_ASSERT_EQUAL_HEX32(0xA5u, TFW_H5_USART_TDR);
}

/* Seeds the registers the hand-over shares with its neighbours: another
 * bank's clock, another APB2 peripheral's clock, and PA8/PA11 as outputs on
 * alternate function 5, so a whole-register write shows. */
#define NEIGHBOUR_AHB2ENR (1u << 2u)
#define NEIGHBOUR_APB2ENR (1u << 12u)
#define NEIGHBOUR_MODER   ((0x1u << (2u * 8u)) | (0x1u << (2u * 11u)))
#define NEIGHBOUR_AFRH    ((0x5u << (4u * (8u & 7u))) | (0x5u << (4u * (11u & 7u))))

static void seed_neighbours(void)
{
    TFW_H5_RCC_AHB2ENR = NEIGHBOUR_AHB2ENR;
    TFW_H5_RCC_APB2ENR = NEIGHBOUR_APB2ENR;
    TFW_H5_GPIO_MODER(VCP_BANK) = NEIGHBOUR_MODER;
    TFW_H5_GPIO_AFRH(VCP_BANK) = NEIGHBOUR_AFRH;
}

/* The hand-over to the application puts USART1, PA9/PA10 and their clocks
 * back as a bare reset leaves them, clearing only its own bits. */
static void test_off_puts_usart1_and_its_pins_back_to_reset(void)
{
    seed_neighbours();
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TC;
    TFW_H5_USART_ICR = 0u;
    tfw_cm_boot_uart_off();
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_ICR_ORECF, TFW_H5_USART_ICR);
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_MODE_ANALOG, mode_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_MODE_ANALOG, mode_of(TFW_H5_VCP_RX_PIN));
    TEST_ASSERT_EQUAL_UINT32(0u, af_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(0u, af_of(TFW_H5_VCP_RX_PIN));
    TEST_ASSERT_EQUAL_UINT32(1u, mode_of(8u));
    TEST_ASSERT_EQUAL_UINT32(1u, mode_of(11u));
    TEST_ASSERT_EQUAL_UINT32(5u, af_of(8u));
    TEST_ASSERT_EQUAL_UINT32(5u, af_of(11u));
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_APB2ENR, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AHB2ENR, TFW_H5_RCC_AHB2ENR);
}

/* An init left off changed nothing, so the hand-over changes nothing either
 * and does not wait for a TC that never comes (ISR stays 0 here: without the
 * TE check this test would not finish). */
static void test_off_after_an_init_left_off_touches_nothing(void)
{
    seed_neighbours();
    TFW_H5_USART_BRR = 0x1234u;
    TFW_H5_USART_ICR = 0u;
    tfw_boot_uart_init(0u);
    tfw_cm_boot_uart_off();
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AHB2ENR, TFW_H5_RCC_AHB2ENR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_APB2ENR, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_MODER, TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AFRH, TFW_H5_GPIO_AFRH(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0x1234u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_ICR);
    TEST_ASSERT_EQUAL_UINT32(0u, mode_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(0u, mode_of(TFW_H5_VCP_RX_PIN));
    TEST_ASSERT_EQUAL_UINT32(0u, af_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(0u, af_of(TFW_H5_VCP_RX_PIN));
}

/* After the hand-over TE is clear, so a stray tx stores nothing. */
static void test_after_off_a_stray_tx_stores_nothing(void)
{
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TC | TFW_H5_USART_ISR_TXE;
    tfw_cm_boot_uart_off();
    TFW_H5_USART_TDR = 0u;
    tfw_boot_uart_tx(0xA5u);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_TDR);
}

static void test_init_over_a_live_usart_writes_its_own_divisor(void)
{
    TFW_H5_USART_BRR = 0x1234u;
    tfw_boot_uart_init(115200u);
    TEST_ASSERT_EQUAL_HEX32(tfw_h5_usart_brr((uint32_t)TFW_CM_CPU_HZ, 115200u), TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE | TFW_H5_USART_CR1_TE,
                            TFW_H5_USART_CR1);
}

static void test_init_over_a_live_usart_clears_its_interrupt_enables(void)
{
    TFW_H5_USART_CR1 = TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE | TFW_H5_USART_CR1_TE |
                       TFW_H5_USART_CR1_RXNEIE | TFW_H5_USART_CR1_TXEIE;
    tfw_boot_uart_init(115200u);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE | TFW_H5_USART_CR1_TE,
                            TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1 & (TFW_H5_USART_CR1_RXNEIE | TFW_H5_USART_CR1_TXEIE));
}

/* Init writes the divisor of the baud it is given, not a fixed one: 9600
 * baud at 64 MHz rounds to 6667 (0x1A0B), and a second init at 115200
 * replaces it with 556 (0x22C). Literals, so a wrong baud cannot cancel
 * out against a recomputed divisor. */
static void test_init_writes_the_divisor_of_the_baud_it_is_given(void)
{
    tfw_boot_uart_init(9600u);
    TEST_ASSERT_EQUAL_HEX32(0x1A0Bu, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE | TFW_H5_USART_CR1_TE,
                            TFW_H5_USART_CR1);
    tfw_boot_uart_init(115200u);
    TEST_ASSERT_EQUAL_HEX32(0x22Cu, TFW_H5_USART_BRR);
}

/* Tx is gated on TE alone: a receive-only USART (UE and RE set, TE clear)
 * with the idle TX flags set stores nothing, and tx leaves CR1 alone. */
static void test_tx_stores_nothing_with_ue_and_re_set_but_te_clear(void)
{
    TFW_H5_USART_CR1 = TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE;
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE | TFW_H5_USART_ISR_TC;
    tfw_boot_uart_tx(0xA5u);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_TDR);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE, TFW_H5_USART_CR1);
}

/* The part resets GPIOA pins to analog (MODER 0b11): init must replace
 * PA9/PA10's mode and AF fields, not OR into them, and leave the rest. */
static void test_init_over_analog_pins_leaves_pa9_and_pa10_on_af7(void)
{
    TFW_H5_GPIO_MODER(VCP_BANK) = 0xFFFFFFFFu;
    TFW_H5_GPIO_AFRH(VCP_BANK) = 0xFFFFFFFFu;
    tfw_boot_uart_init(115200u);
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_MODE_AF, mode_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_MODE_AF, mode_of(TFW_H5_VCP_RX_PIN));
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_VCP_AF, af_of(TFW_H5_VCP_TX_PIN));
    TEST_ASSERT_EQUAL_UINT32(TFW_H5_VCP_AF, af_of(TFW_H5_VCP_RX_PIN));
    TEST_ASSERT_EQUAL_HEX32(0xFFEBFFFFu, TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFF77Fu, TFW_H5_GPIO_AFRH(VCP_BANK));
}

/* An idle transmitter (TXE and TC set) with no byte received is the steady
 * state of a polled console: rx reports nothing and touches nothing. */
static void test_rx_with_only_the_idle_tx_flags_returns_0(void)
{
    uint8_t b = 0x5Au;
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE | TFW_H5_USART_ISR_TC;
    TFW_H5_USART_RDR = 0xA5u;
    TEST_ASSERT_EQUAL_INT(0, tfw_boot_uart_rx(&b));
    TEST_ASSERT_EQUAL_HEX8(0x5Au, b);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_ICR);
}

/* The hand-over leaves CR1 at its reset value, interrupt enables included:
 * the application must not start with a live RXNEIE/TXEIE and no handler. */
static void test_off_clears_the_interrupt_enables_set_after_init(void)
{
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_CR1 |= TFW_H5_USART_CR1_RXNEIE | TFW_H5_USART_CR1_TXEIE;
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TC;
    tfw_cm_boot_uart_off();
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
}

/* The hand-over is gated on TE alone: a receive-only USART (UE|RE, TE clear)
 * was not set up by tfw-boot, so its CR1, divisor, pins and clocks stay. */
static void test_off_leaves_a_receive_only_usart_alone(void)
{
    seed_neighbours();
    TFW_H5_USART_CR1 = TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE;
    TFW_H5_USART_BRR = 0x1234u;
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TC;
    TFW_H5_USART_ICR = 0u;
    tfw_cm_boot_uart_off();
    TEST_ASSERT_EQUAL_HEX32(0x5u, TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0x1234u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_ICR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_MODER, TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AFRH, TFW_H5_GPIO_AFRH(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_APB2ENR, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AHB2ENR, TFW_H5_RCC_AHB2ENR);
}

/* The hand-over reads TE alone, the bit init sets last and off clears; UE is
 * not consulted, so TE set with UE clear is still torn down to reset. */
static void test_off_tears_down_a_usart_with_te_set_and_ue_clear(void)
{
    seed_neighbours();
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_CR1 = TFW_H5_USART_CR1_TE;
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TC;
    TFW_H5_USART_ICR = 0u;
    tfw_cm_boot_uart_off();
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_ICR_ORECF, TFW_H5_USART_ICR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_MODER | (0x3u << 18u) | (0x3u << 20u),
                            TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AFRH, TFW_H5_GPIO_AFRH(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_APB2ENR, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AHB2ENR, TFW_H5_RCC_AHB2ENR);
}

/* Tx reads TE alone too: with TE set and UE clear the byte goes to TDR, and
 * tx leaves CR1 alone. */
static void test_tx_writes_tdr_with_te_set_and_ue_clear(void)
{
    TFW_H5_USART_CR1 = TFW_H5_USART_CR1_TE;
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE;
    tfw_boot_uart_tx(0xA5u);
    TEST_ASSERT_EQUAL_HEX32(0xA5u, TFW_H5_USART_TDR);
    TEST_ASSERT_EQUAL_HEX32(0x8u, TFW_H5_USART_CR1);
}

/* An idle transmitter reads TXE and TC together: tx tests the TXE bit alone,
 * not the whole register, and leaves CR1 as init set it. */
static void test_tx_writes_tdr_with_the_idle_flags_set(void)
{
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE | TFW_H5_USART_ISR_TC;
    tfw_boot_uart_tx(0x5Au);
    TEST_ASSERT_EQUAL_HEX32(0x5Au, TFW_H5_USART_TDR);
    TEST_ASSERT_EQUAL_HEX32(0xDu, TFW_H5_USART_CR1);
}

/* A host typing while tfw-boot prints sets RXNE (and ORE) mid-transmit: tx
 * still sends, reads no RDR and clears no flag, leaving both for rx. */
static void test_tx_with_a_byte_and_an_overrun_waiting_leaves_them_for_rx(void)
{
    uint8_t b = 0u;

    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE | TFW_H5_USART_ISR_RXNE | TFW_H5_USART_ISR_ORE;
    TFW_H5_USART_RDR = 0x3Cu;
    TFW_H5_USART_ICR = 0u;
    tfw_boot_uart_tx(0xC3u);
    TEST_ASSERT_EQUAL_HEX32(0xC3u, TFW_H5_USART_TDR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_ICR);
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_uart_rx(&b));
    TEST_ASSERT_EQUAL_HEX8(0x3Cu, b);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_ICR_ORECF, TFW_H5_USART_ICR);
}

/* 8 Mbaud at 64 MHz rounds to divisor 8, below BRR's floor of 16: init
 * must take its early return on the divisor, not on baud 0, so no clock,
 * pin, BRR or CR1 is written and a later tx with TXE set stores nothing. */
static void test_init_at_a_baud_too_fast_for_the_clock_writes_nothing(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr((uint32_t)TFW_CM_CPU_HZ, 8000000u));
    tfw_boot_uart_init(8000000u);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_RCC_AHB2ENR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_GPIO_AFRH(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE;
    tfw_boot_uart_tx(0xA5u);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_TDR);
}

/* 900 baud at 64 MHz rounds to divisor 71111, above BRR's 0xFFFF: init
 * leaves the USART off, so the hand-over returns on its TE gate and leaves
 * the neighbouring clocks and pins, and ICR, as they were. */
static void test_init_at_a_baud_too_slow_for_the_clock_leaves_off_nothing_to_undo(void)
{
    seed_neighbours();
    TFW_H5_USART_ICR = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_h5_usart_brr((uint32_t)TFW_CM_CPU_HZ, 900u));
    tfw_boot_uart_init(900u);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
    tfw_cm_boot_uart_off();
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AHB2ENR, TFW_H5_RCC_AHB2ENR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_APB2ENR, TFW_H5_RCC_APB2ENR);
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_MODER, TFW_H5_GPIO_MODER(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(NEIGHBOUR_AFRH, TFW_H5_GPIO_AFRH(VCP_BANK));
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_ICR);
}

/* A timer signal stands in for the transmitter: its first tick notes what
 * the spinning call has written so far and then sets the flag it spins on
 * (TC for the hand-over, TXE for tx). A call that does not wait returns
 * before the first tick. Tick 10 and later set every ISR bit, so a broken
 * wait cannot hang the suite. ISR, CR1, BRR and TDR are allocated before the
 * timer is armed, so the handler only finds words, never adds one. */
static volatile sig_atomic_t ticks;
static volatile uint32_t tick_flag, seen_cr1, seen_brr, seen_tdr;
static struct sigaction old_action;

static void on_tick(int sig)
{
    (void)sig;
    ticks++;
    if (ticks == 1) {
        seen_cr1 = TFW_H5_USART_CR1;
        seen_brr = TFW_H5_USART_BRR;
        seen_tdr = TFW_H5_USART_TDR;
        TFW_H5_USART_ISR |= tick_flag;
    } else if (ticks >= 10) {
        TFW_H5_USART_ISR = 0xFFFFFFFFu;
    }
}

static void arm(uint32_t flag)
{
    struct sigaction sa;
    struct itimerval it = {{0, 2000}, {0, 2000}};

    ticks = 0;
    tick_flag = flag;
    sa.sa_handler = on_tick;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    TEST_ASSERT_EQUAL_INT(0, sigaction(SIGALRM, &sa, &old_action));
    TEST_ASSERT_EQUAL_INT(0, setitimer(ITIMER_REAL, &it, NULL));
}

static void disarm(void)
{
    struct itimerval it = {{0, 0}, {0, 0}};

    TEST_ASSERT_EQUAL_INT(0, setitimer(ITIMER_REAL, &it, NULL));
    TEST_ASSERT_EQUAL_INT(0, sigaction(SIGALRM, &old_action, NULL));
}

/* The hand-over waits for TC, the last byte's stop bit out, before it turns
 * the USART off: while TC is clear CR1 and BRR are still init's, and only
 * after it sets are they 0. */
static void test_off_waits_for_tc_before_it_turns_the_usart_off(void)
{
    uint32_t brr = tfw_h5_usart_brr((uint32_t)TFW_CM_CPU_HZ, 115200u);

    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = TFW_H5_USART_ISR_TXE;
    TFW_H5_USART_TDR = 0u;
    arm(TFW_H5_USART_ISR_TC);
    tfw_cm_boot_uart_off();
    disarm();
    TEST_ASSERT_TRUE(ticks >= 1);
    TEST_ASSERT_EQUAL_HEX32(TFW_H5_USART_CR1_UE | TFW_H5_USART_CR1_RE | TFW_H5_USART_CR1_TE,
                            seen_cr1);
    TEST_ASSERT_EQUAL_HEX32(brr, seen_brr);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, TFW_H5_USART_BRR);
}

/* tx waits for TXE before it stores: while TXE is clear TDR keeps the byte
 * before, and the new byte lands only once TXE sets. */
static void test_tx_waits_for_txe_before_it_stores(void)
{
    tfw_boot_uart_init(115200u);
    TFW_H5_USART_ISR = 0u;
    TFW_H5_USART_TDR = 0x11u;
    arm(TFW_H5_USART_ISR_TXE);
    tfw_boot_uart_tx(0xA5u);
    disarm();
    TEST_ASSERT_TRUE(ticks >= 1);
    TEST_ASSERT_EQUAL_HEX32(0x11u, seen_tdr);
    TEST_ASSERT_EQUAL_HEX32(0xA5u, TFW_H5_USART_TDR);
}

/* Each register the calls under test look up, in order, with the value it
 * holds once they go on to the next one; lookups of one register in a row
 * are one step. The linker's --wrap puts this in front of the model. */
struct step {
    uintptr_t at;
    uint32_t  val;
};
#define STEPS_MAX 32u
static struct step steps[STEPS_MAX];
static unsigned steps_used;
static int logging;

volatile uint32_t *__real_tfw_cm_model_reg(uintptr_t addr);
volatile uint32_t *__wrap_tfw_cm_model_reg(uintptr_t addr);

static void close_step(void)
{
    if (steps_used > 0u) {
        steps[steps_used - 1u].val = regfile_model_peek(steps[steps_used - 1u].at);
    }
}

volatile uint32_t *__wrap_tfw_cm_model_reg(uintptr_t addr)
{
    if (logging && (steps_used == 0u || steps[steps_used - 1u].at != addr)) {
        close_step();
        TEST_ASSERT_TRUE_MESSAGE(steps_used < STEPS_MAX, "step log full");
        steps[steps_used++].at = addr;
    }
    return __real_tfw_cm_model_reg(addr);
}

static void log_steps(void)
{
    steps_used = 0u;
    logging = 1;
}

static void expect_steps(const struct step *want, unsigned n)
{
    unsigned i;

    logging = 0;
    close_step();
    TEST_ASSERT_EQUAL_UINT(n, steps_used);
    for (i = 0u; i < n; i++) {
        TEST_ASSERT_EQUAL_HEX32_MESSAGE((uint32_t)want[i].at, (uint32_t)steps[i].at, "register");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(want[i].val, steps[i].val, "value");
    }
}
#define EXPECT_STEPS(want) expect_steps((want), (unsigned)(sizeof(want) / sizeof((want)[0])))

/* A board's console by literal, none of it from soc_console.h: the USART, its
 * clock enable, its pins' bank and what the two pins' fields hold. */
struct console {
    uintptr_t usart, enr, gpio;
    uint32_t  en, bank_en, afrh, moder_af, moder_analog;
};

/* USART1 on PA9 and PA10: APB2ENR bit 14, GPIOAEN. */
static const struct console dk_console = {
    0x40013800u, 0x44020CA4u, 0x42020000u, 0x4000u, 0x1u, 0x770u, 0x280000u, 0x3C0000u,
};
/* USART3 on PD8 and PD9: APB1LENR bit 18, GPIODEN. */
static const struct console nucleo_console = {
    0x40004800u, 0x44020C9Cu, 0x42020C00u, 0x40000u, 0x8u, 0x77u, 0xA0000u, 0xF0000u,
};

/* tfw-boot drives the USART and the pins of the board it is built for, the
 * same writes in the same order on both boards. */
static void test_the_boot_uart_is_the_boards_console(void)
{
    const struct console *c = (TFW_BOARD_ID == 0x47u) ? &nucleo_console : &dk_console;
    const uintptr_t ahb2enr = 0x44020C8Cu, moder = c->gpio, afrh = c->gpio + 0x24u;
    const uintptr_t cr1 = c->usart, brr = c->usart + 0x0Cu, isr = c->usart + 0x1Cu;
    const uintptr_t icr = c->usart + 0x20u, rdr = c->usart + 0x24u, tdr = c->usart + 0x28u;
    const struct step init[] = {
        {ahb2enr, c->bank_en}, {c->enr, c->en}, {afrh, c->afrh}, {moder, c->moder_af},
        {cr1, 0u}, {brr, 0x22Cu}, {cr1, 0xDu},
    };
    const struct step rx[] = {{isr, 0x28u}, {icr, 0x8u}, {rdr, 0x3Cu}};
    const struct step tx[] = {{cr1, 0xDu}, {isr, 0xC0u}, {tdr, 0xA5u}};
    const struct step off[] = {
        {cr1, 0xDu}, {isr, 0xC0u}, {cr1, 0u}, {brr, 0u}, {icr, 0x8u},
        {moder, c->moder_analog}, {afrh, 0u}, {c->enr, 0u}, {ahb2enr, 0u},
    };
    uint8_t b = 0u;

    log_steps();
    tfw_boot_uart_init(115200u);
    EXPECT_STEPS(init);

    regfile_model_poke(isr, 0x28u);     /* RXNE and ORE */
    regfile_model_poke(rdr, 0x3Cu);
    log_steps();
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_boot_uart_rx(&b));
    EXPECT_STEPS(rx);
    TEST_ASSERT_EQUAL_HEX8(0x3Cu, b);

    regfile_model_poke(isr, 0xC0u);     /* TXE and TC */
    log_steps();
    tfw_boot_uart_tx(0xA5u);
    EXPECT_STEPS(tx);

    regfile_model_poke(icr, 0u);
    log_steps();
    tfw_cm_boot_uart_off();
    EXPECT_STEPS(off);
}

/* The STM32H573I-DK's cases, written on USART1's and PA9/PA10's own names. */
static void run_the_usart1_cases(void)
{
    RUN_TEST(test_a_zero_divisor_writes_nothing);
    RUN_TEST(test_a_baud_too_fast_for_the_divisor_writes_nothing);
    RUN_TEST(test_init_sets_cr1_and_brr);
    RUN_TEST(test_init_puts_the_pins_on_their_alternate_function);
    RUN_TEST(test_rx_clears_an_overrun_and_returns_0_with_no_byte);
    RUN_TEST(test_rx_takes_rdr_with_rxne_set);
    RUN_TEST(test_rx_takes_the_byte_beside_an_overrun_and_clears_ore);
    RUN_TEST(test_rx_takes_rdr_with_the_idle_flags_set);
    RUN_TEST(test_rx_clears_an_overrun_and_takes_the_byte_waiting);
    RUN_TEST(test_tx_stores_nothing_while_te_is_clear);
    RUN_TEST(test_tx_writes_tdr_once_enabled);
    RUN_TEST(test_off_puts_usart1_and_its_pins_back_to_reset);
    RUN_TEST(test_off_after_an_init_left_off_touches_nothing);
    RUN_TEST(test_after_off_a_stray_tx_stores_nothing);
    RUN_TEST(test_init_over_a_live_usart_writes_its_own_divisor);
    RUN_TEST(test_init_over_a_live_usart_clears_its_interrupt_enables);
    RUN_TEST(test_init_writes_the_divisor_of_the_baud_it_is_given);
    RUN_TEST(test_tx_stores_nothing_with_ue_and_re_set_but_te_clear);
    RUN_TEST(test_init_over_analog_pins_leaves_pa9_and_pa10_on_af7);
    RUN_TEST(test_rx_with_only_the_idle_tx_flags_returns_0);
    RUN_TEST(test_off_clears_the_interrupt_enables_set_after_init);
    RUN_TEST(test_off_leaves_a_receive_only_usart_alone);
    RUN_TEST(test_off_tears_down_a_usart_with_te_set_and_ue_clear);
    RUN_TEST(test_tx_writes_tdr_with_te_set_and_ue_clear);
    RUN_TEST(test_tx_writes_tdr_with_the_idle_flags_set);
    RUN_TEST(test_tx_with_a_byte_and_an_overrun_waiting_leaves_them_for_rx);
    RUN_TEST(test_init_at_a_baud_too_fast_for_the_clock_writes_nothing);
    RUN_TEST(test_init_at_a_baud_too_slow_for_the_clock_leaves_off_nothing_to_undo);
    RUN_TEST(test_off_waits_for_tc_before_it_turns_the_usart_off);
    RUN_TEST(test_tx_waits_for_txe_before_it_stores);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_boot_uart_is_the_boards_console);
    if (TFW_BOARD_ID == 0x43u) {
        run_the_usart1_cases();
    }
    return UNITY_END();
}
