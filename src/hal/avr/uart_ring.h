/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

/*
 * The byte link's two single-producer/single-consumer rings, for hal_uart.c and
 * hal_uart_soft.c. An image links one of the two, and that one includes this
 * file: it DEFINES the rings and tfw_hal_uart_rx, so a second include in an
 * image is a duplicate symbol. How the transmitter is started, and when it is
 * idle, is each driver's own.
 *
 * NO LOCKS, and none are needed. Each ring has exactly one writer and one
 * reader, and they are in different contexts: the ISR fills RX and drains TX,
 * main() drains RX and fills TX. With power-of-two sizes and uint8_t indices,
 * each index is written by one side only and read by the other, and a byte-wide
 * load or store on AVR is a single instruction and therefore atomic. The byte is
 * stored before the index that publishes it.
 *
 * The sizes must stay <= 256 for that to hold: at 512 the indices are two bytes,
 * and the reader can observe a half-updated one -- a corruption that appears
 * under load, looks like line noise, and is very hard to attribute.
 */
#ifndef TFW_AVR_UART_RING_H
#define TFW_AVR_UART_RING_H

#include <stdint.h>

#include "tfw/hal.h"
#include "tfw/config.h"

#ifndef TFW_UART_RX_RING
#define TFW_UART_RX_RING 64u
#endif
#ifndef TFW_UART_TX_RING
#define TFW_UART_TX_RING 64u
#endif

_Static_assert((TFW_UART_RX_RING & (TFW_UART_RX_RING - 1u)) == 0u,
               "TFW_UART_RX_RING must be a power of two: the index wraps by masking");
_Static_assert((TFW_UART_TX_RING & (TFW_UART_TX_RING - 1u)) == 0u,
               "TFW_UART_TX_RING must be a power of two: the index wraps by masking");
_Static_assert(TFW_UART_RX_RING <= 256u && TFW_UART_TX_RING <= 256u,
               "ring indices must fit in a uint8_t, or the lock-free single-writer "
               "property depends on a multi-byte store being atomic, which it is not");

static volatile uint8_t rx_buf[TFW_UART_RX_RING];
static volatile uint8_t rx_head, rx_tail;   /* head: ISR writes. tail: main writes. */

static volatile uint8_t tx_buf[TFW_UART_TX_RING];
static volatile uint8_t tx_head, tx_tail;   /* head: main writes. tail: ISR writes. */

/* The receive ISR's step. A full ring drops the byte rather than overwriting the
 * oldest. The framer above sees a CRC failure or a bad length and resynchronises,
 * which is a recoverable frame loss; silently replacing bytes inside a frame
 * would produce a corrupt frame that still passes a length check. */
static inline void uart_ring_rx_put(uint8_t d)
{
    uint8_t next = (uint8_t)((rx_head + 1u) & (TFW_UART_RX_RING - 1u));

    if (next != rx_tail) {
        rx_buf[rx_head] = d;
        rx_head         = next;
    }
}

/* The transmit ISR's step, once it has read tx_buf[tx_tail]. */
static inline void uart_ring_tx_pop(void)
{
    tx_tail = (uint8_t)((tx_tail + 1u) & (TFW_UART_TX_RING - 1u));
}

/* tfw_hal_uart_tx_try's step, before the driver starts its transmitter. 0 when
 * the ring is full: the caller retries at its next poll. */
static inline uint8_t uart_ring_tx_put(uint8_t byte)
{
    uint8_t next = (uint8_t)((tx_head + 1u) & (TFW_UART_TX_RING - 1u));

    if (next == tx_tail) {
        return 0u;
    }
    tx_buf[tx_head] = byte;
    tx_head         = next;
    return 1u;
}

uint8_t tfw_hal_uart_rx(uint8_t *out)
{
    if (rx_tail == rx_head) {
        return 0u;
    }
    *out    = rx_buf[rx_tail];
    rx_tail = (uint8_t)((rx_tail + 1u) & (TFW_UART_RX_RING - 1u));
    return 1u;
}

#endif /* TFW_AVR_UART_RING_H */
