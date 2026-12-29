/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host's side of the wire protocol's framing, for the simavr harnesses:
 * building a request and finding its response in what the device has sent.
 */
#ifndef TFW_TEST_SIM_FRAME_H
#define TFW_TEST_SIM_FRAME_H

#include <stdint.h>

#include "tfw/protocol.h"
#include "crc16.h"

/* Writes the request to out, which must hold plen + 6 bytes; its length. */
static inline unsigned frame_request(uint8_t *out, uint8_t seq, uint8_t cmd,
                                     const uint8_t *payload, uint8_t plen)
{
    unsigned i = 0;
    uint16_t crc;

    out[i++] = TFW_SOF;
    out[i++] = (uint8_t)(2u + plen);
    out[i++] = seq;
    out[i++] = cmd;
    for (uint8_t k = 0; k < plen; k++) { out[i++] = payload[k]; }
    crc = tfw_crc16(&out[1], (uint16_t)(i - 1u));
    out[i++] = (uint8_t)(crc & 0xFFu);
    out[i++] = (uint8_t)(crc >> 8);
    return i;
}

/* The index in buf[0..n) of the SOF of the first complete, CRC-valid frame at
 * or after `from` that answers `seq`, or -1. Only a frame whose LEN byte is
 * min_len to max_len counts; *len is that byte. An event sets the response bit
 * too: a caller that must pass over one looks again from the index after it. */
static inline int frame_find(const uint8_t *buf, unsigned n, unsigned from, uint8_t seq,
                             unsigned min_len, unsigned max_len, unsigned *len)
{
    for (unsigned i = from; i + 6u <= n; i++) {
        unsigned l, total;
        uint16_t want, got;

        if (buf[i] != TFW_SOF) { continue; }
        l = buf[i + 1u];
        if (l < min_len || l > max_len) { continue; }
        total = l + TFW_FRAME_OVERHEAD;
        if (i + total > n) { continue; }
        want = tfw_crc16(&buf[i + 1u], (uint16_t)(l + 1u));
        got  = (uint16_t)(buf[i + total - 2u] | ((uint16_t)buf[i + total - 1u] << 8));
        if (want != got) { continue; }
        if (buf[i + 2u] != seq) { continue; }
        if (!(buf[i + 3u] & TFW_OP_RESPONSE_BIT)) { continue; }
        *len = l;
        return (int)i;
    }
    return -1;
}

#endif
