/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The sector read-modify-write of a flash that erases a whole sector at a
 * time: read the sector, lay the bytes over it, hand it back to be erased and
 * programmed whole. A sector that already holds the bytes is not written, so
 * no erase is spent on a write that changes nothing.
 *
 * The part's file (rp2350/rp_flash.c, mcxn94x/mcxn_flash.c) owns the rest: the
 * bounds check, before the call, and the erase, the program and any read-back,
 * inside its write callback. The STM32H5 does not come through here: h5_flash.c
 * merges by quad-word and erases only when a programmed one changes.
 */
#ifndef TFW_BOOT_CM_FLASH_OVERLAY_H
#define TFW_BOOT_CM_FLASH_OVERLAY_H

#include <stdint.h>
#include <string.h>

#include "core/secure_zero.h"
#include "tfw/status.h"

struct tfw_flash_overlay {
    uint32_t base;          /* the address of the flash's first byte */
    uint32_t sector_len;    /* a power of two; base is a multiple of it */
    uint8_t *sector;        /* sector_len bytes of SRAM */
    /* One sector, by its offset from base: read into buf, and erased and
     * programmed from buf. ctx is passed through. */
    void (*read)(void *ctx, uint32_t off, uint8_t *buf);
    tfw_status_t (*write)(void *ctx, uint32_t off, const uint8_t *buf);
    void *ctx;
};

/* Writes len bytes at addr, sector by sector in address order, and stops at
 * the first sector whose write fails, with its status. The caller has checked
 * that the span lies in the flash. */
static inline tfw_status_t tfw_flash_overlay_update(const struct tfw_flash_overlay *f,
                                                    uint32_t addr, const uint8_t *data,
                                                    uint32_t len)
{
    tfw_status_t st = TFW_OK;

    while (len != 0u && st == TFW_OK) {
        uint32_t off   = addr - f->base;
        uint32_t start = off & ~(f->sector_len - 1u);
        uint32_t at    = off - start;
        uint32_t n     = f->sector_len - at;

        if (n > len) {
            n = len;
        }
        f->read(f->ctx, start, f->sector);
        if (memcmp(&f->sector[at], data, n) != 0) {
            memcpy(&f->sector[at], data, n);
            st = f->write(f->ctx, start, f->sector);
        }
        addr += n;
        data += n;
        len  -= n;
    }
    /* The block's bytes do not outlive the write in SRAM the application
     * takes over. */
    tfw_secure_zero(f->sector, f->sector_len);
    return st;
}

#endif /* TFW_BOOT_CM_FLASH_OVERLAY_H */
