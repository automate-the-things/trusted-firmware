/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CORE_LE32_H
#define TFW_CORE_LE32_H

#include <stdint.h>

/* Writes v at p, least significant byte first: the byte order of every integer
 * in an evidence frame (include/tfw/protocol.h), which src/caps/attest.c and
 * src/tz/dice_core.c both lay out. */
static inline void tfw_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v);
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

#endif /* TFW_CORE_LE32_H */
