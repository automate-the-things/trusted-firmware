/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The net-bridge mode's loopback socket (#55 slice 3): the harness's half of a
 * TCP connection that the simulated W5100's socket 0 opens, carried to a real
 * listener on 127.0.0.1. Its own file because boot_harness.c names a static
 * send() of its own, which <sys/socket.h> would collide with. */
#ifndef TFW_BOOT_HARNESS_BRIDGE_H
#define TFW_BOOT_HARNESS_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

/* Connect to 127.0.0.1:port, retrying once a second for up to wait_s seconds
 * (the listener may still be compiling). The socket, or -1. */
int  tfw_bridge_connect(uint16_t port, unsigned wait_s);
/* Write all n bytes: 0, or -1 when the far end is gone. */
int  tfw_bridge_write(int fd, const uint8_t *b, size_t n);
/* Bytes ready now, without waiting, at most cap (the rest stays queued in TCP):
 * the count, 0 for none or cap 0, TFW_BRIDGE_EOF when the far end closed in
 * order, TFW_BRIDGE_ERR when the poll or the receive failed for good (a reset,
 * a bad socket): a failed transfer, never a clean close. */
#define TFW_BRIDGE_EOF (-1L)
#define TFW_BRIDGE_ERR (-2L)
long tfw_bridge_read(int fd, uint8_t *b, size_t cap);
void tfw_bridge_close(int fd);
/* The frame trace, on when TFW_SIMAVR_BRIDGE_TRACE names a file: one line per
 * chunk that crosses the bridge, its direction ('>' device to listener, '<'
 * listener to device), the simulated and the wall time in seconds, its length
 * and its bytes in hex. Off, it costs one getenv. */
void tfw_bridge_trace(char dir, double sim_s, const uint8_t *b, size_t n);
/* A note in the trace (a state change, an end): the same times, no bytes. */
void tfw_bridge_trace_note(double sim_s, const char *what);

#endif /* TFW_BOOT_HARNESS_BRIDGE_H */
