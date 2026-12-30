/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * SHA-256 over a whole application image, for the host programs that sign one:
 * tfw_sha256_update takes a 16-bit length, and an image can be longer.
 */
#ifndef TFW_TEST_SHA256_SPAN_H
#define TFW_TEST_SHA256_SPAN_H

#include <stdint.h>

#include "sha256.h"

static inline void sha256_span(const uint8_t *p, uint32_t n, uint8_t out[32])
{
    tfw_sha256_t ctx;
    uint32_t     off = 0u;

    tfw_sha256_init(&ctx);
    while (off < n) {
        uint32_t left = n - off;
        uint16_t take = left > 32768uL ? (uint16_t)32768u : (uint16_t)left;
        tfw_sha256_update(&ctx, &p[off], take);
        off += take;
    }
    tfw_sha256_final(&ctx, out);
}

#endif
