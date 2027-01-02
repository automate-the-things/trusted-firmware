/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The transport's byte link, substituted at link time like the HAL.
 *
 * A serial-only image links src/proto/link_serial.c: the UART and nothing
 * else. An Ethernet image links src/proto/link_eth.c, which serves the UART and
 * a W5x00 socket to the same transport. An ETH_MAC=1 image links the SoC's
 * hal_eth_wire.c instead: the UART and one TCP connection (hal_eth_wire_tcp.c).
 * The transport keeps one framer and one
 * response buffer either way; the link decides which wire a byte came from and
 * which one its reply goes back on.
 *
 * Nothing here blocks.
 */
#ifndef TFW_LINK_H
#define TFW_LINK_H

#include <stdint.h>

/* Advances whatever the link runs between bytes -- for Ethernet, the socket
 * state and the reconnect schedule. Called once per transport pass. */
void    tfw_link_poll(void);

/* 1 if a byte was taken. hold is set while a frame is partly received: the
 * link then reads only the wire that frame arrived on, so two hosts' frames
 * never interleave in the one framer. */
uint8_t tfw_link_rx(uint8_t *out, uint8_t hold);

/* 1 if the byte was taken, 0 to retry on a later pass. A reply goes back on
 * the wire its request came from; serial set sends on the UART regardless,
 * which is where events go. A reply owed to a wire that has gone is taken and
 * dropped, so a dead peer never holds the transport. */
uint8_t tfw_link_tx_try(uint8_t byte, uint8_t serial);

/* The response or event just written is complete. */
void    tfw_link_tx_done(uint8_t serial);

/* 1 if the wire the current frame arrived on may run cmd. */
uint8_t tfw_link_admits(uint8_t cmd);

/* 1, once, if the peer has changed since the last call (a connection dropped
 * or replaced): the transport then forgets any partly received frame and any
 * reply still owed, so the new peer's first request is not read as the old
 * frame's tail. */
uint8_t tfw_link_take_reset(void);

/* 1 when the frame being handled arrived on another connection than the last
 * frame handled -- the other wire, or a TCP peer that has reconnected since --
 * and 0 otherwise; the transport asks once per frame. It then drops what the
 * last connection left held (OTA_AUTH's authorization) and its session. A
 * serial-only link has one connection and always answers 0, so an image
 * without Ethernet carries none of that. */
uint8_t tfw_link_new_conn(void);

/* 1 when a deferred reset may go: the UART has sent everything and no reply is
 * owed to a network peer. A reply that stays owed holds the answer at 0 for
 * TFW_LINK_ETH_TX_STALL_MS (link_eth.h) from the first time of asking, no
 * longer, so no peer holds the reset. A serial-only link asks the UART and
 * nothing else. */
uint8_t tfw_link_tx_idle(void);

#endif /* TFW_LINK_H */
