/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Little-endian 32-bit field access, for every boot-side layout: the platform
 * block, the image trailer, the update request, the handoff block, the store's
 * MARK and the OTA commands.
 *
 * Inline, so a link that takes one of those files needs no other for the pair.
 */
#ifndef TFW_BOOT_LE_H
#define TFW_BOOT_LE_H

#include <stdint.h>

static inline uint32_t tfw_boot_rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static inline void tfw_boot_wr_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

#endif /* TFW_BOOT_LE_H */
