/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include <avr/io.h>
#include <avr/interrupt.h>

#include "tfw/hal.h"
#include "tfw/config.h"

/* The USART register names come from avr_usart_regs.h, which the bootloader
 * includes too -- see that file for why they are pasted from TFW_UART_N and why
 * the interrupt vector names are not. */
#include "avr_usart_regs.h"
/* The interrupt-driven USART's two rings and tfw_hal_uart_rx, and why neither
 * ring needs a lock. */
#include "uart_ring.h"

/* The UCSRnA bits that read set when the line is idle: none until the first
 * byte is sent, because TXC is never raised before that; then TXC. */
static volatile uint8_t tx_done;            /* ISR writes. */

tfw_status_t tfw_hal_uart_init(uint32_t baud)
{
    /* Double-speed mode: at 16 MHz and 115200 the normal divisor has 3.5%
     * error, which is outside what a UART tolerates over a full frame. U2X
     * halves it to 2.1% and the link works. UBRRn is 12 bits (UBRRnH 7:4
     * are reserved), so a rate whose divisor exceeds 4096, a rate above
     * F_CPU/8 and baud 0 are refused before any register is written. */
    uint16_t ubrr;

    if (baud == 0u || baud > F_CPU / 8UL || F_CPU / (8UL * baud) > 4096UL) {
        return TFW_ERR_RANGE;
    }
    ubrr = (uint16_t)((F_CPU / (8UL * baud)) - 1UL);

    TFW_UBRRH = (uint8_t)(ubrr >> 8);
    TFW_UBRRL = (uint8_t)(ubrr & 0xFFu);
    TFW_UCSRA = (uint8_t)_BV(TFW_U2X);
    TFW_UCSRC = (uint8_t)(_BV(TFW_UCSZ1) | _BV(TFW_UCSZ0));          /* 8N1 */
    TFW_UCSRB = (uint8_t)(_BV(TFW_RXEN) | _BV(TFW_TXEN) | _BV(TFW_RXCIE));
    rx_head = rx_tail = tx_head = tx_tail = 0u;
    return TFW_OK;
}

ISR(TFW_UART_RX_VECT)
{
    uart_ring_rx_put(TFW_UDR);
}

ISR(TFW_UART_UDRE_VECT)
{
    if (tx_tail == tx_head) {
        TFW_UCSRB = (uint8_t)(TFW_UCSRB & (uint8_t)~_BV(TFW_UDRIE));  /* nothing left */
        return;
    }
    TFW_UDR = tx_buf[tx_tail];
    uart_ring_tx_pop();
    /* TXC stays set from an earlier frame until a 1 is written to it. Cleared
     * after the load, so that a frame ending just before it leaves nothing
     * behind, and well before this byte's own frame can end. U2X is written
     * back and the error flags are written 0, as the datasheet asks. */
    TFW_UCSRA = (uint8_t)(_BV(TFW_U2X) | _BV(TFW_TXC));
    tx_done   = (uint8_t)_BV(TFW_TXC);
}

uint8_t tfw_hal_uart_tx_try(uint8_t byte)
{
    if (!uart_ring_tx_put(byte)) {
        return 0u;
    }
    TFW_UCSRB = (uint8_t)(TFW_UCSRB | _BV(TFW_UDRIE));
    return 1u;
}

/* 1 when the ring is empty and the last byte has left the shift register, and
 * before anything was sent. The deferred reset waits on this: with the ring
 * drained but the last byte still shifting out, a reset truncates the final
 * character of the acknowledgement the host is waiting for. */
uint8_t tfw_hal_uart_tx_idle(void)
{
    return (uint8_t)(tx_head == tx_tail
                     && (uint8_t)(tx_done & (uint8_t)~TFW_UCSRA) == 0u);
}
