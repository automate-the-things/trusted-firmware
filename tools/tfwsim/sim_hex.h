/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tools/tfwsim/sim_hex.h -- the hex decoder tfwsim's options and presets share.
 */
#ifndef TFWSIM_SIM_HEX_H
#define TFWSIM_SIM_HEX_H

#include <stddef.h>
#include <stdint.h>

static inline int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') { return c - '0'; }
    if (c >= 'a' && c <= 'f') { return c - 'a' + 10; }
    if (c >= 'A' && c <= 'F') { return c - 'A' + 10; }
    return -1;
}

/* Decodes exactly n bytes of hex from s[0..len); -1 on any other shape. Reads
 * no character past the first that is not hex, a string's NUL included. */
static inline int hex_bytes(const char *s, size_t len, uint8_t *out, size_t n)
{
    size_t i;

    if (len != n * 2u) { return -1; }
    for (i = 0; i < n; i++) {
        int hi = hex_nibble(s[2u * i]);
        int lo = (hi < 0) ? -1 : hex_nibble(s[2u * i + 1u]);

        if (lo < 0) { return -1; }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

#endif /* TFWSIM_SIM_HEX_H */
