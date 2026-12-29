/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * CRC-32 (IEEE 802.3, reflected, polynomial 0xEDB88320, initial and final
 * value all ones), bit by bit: no table in flash or RAM.
 */
#ifndef TFW_CORE_CRC32_H
#define TFW_CORE_CRC32_H

#include <stdint.h>

/* The CRC over `n` bytes at `p`, as `seed` continues it: pass 0 to start, and
 * the value so far to go on. */
uint32_t tfw_crc32(uint32_t seed, const uint8_t *p, uint32_t n);

#endif
