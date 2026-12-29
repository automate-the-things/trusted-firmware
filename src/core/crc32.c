/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#include "crc32.h"

uint32_t tfw_crc32(uint32_t seed, const uint8_t *p, uint32_t n)
{
    uint32_t crc = ~seed, i, b;

    for (i = 0u; i < n; i++) {
        crc ^= p[i];
        for (b = 0u; b < 8u; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}
