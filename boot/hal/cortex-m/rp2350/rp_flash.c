/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The read-modify-write tfw-boot's flash writes go through on the RP2350
 * (rp_flash.h): flash_overlay.h's, over 4 KiB sectors. The bounds check and
 * the read-back are here.
 *
 * No register and no ROM call here, so the host test links this file as it
 * is and supplies the sector functions over a RAM flash.
 */

#include <stddef.h>
#include <stdint.h>

#include "../flash_overlay.h"
#include "rp_flash.h"

/* One sector, in SRAM: the ROM programs from it while XIP is off, when no
 * byte in flash can be read. */
static uint8_t sector[TFW_RP_FLASH_SECTOR];

static void read_sector(void *ctx, uint32_t off, uint8_t *buf)
{
    (void)ctx;
    tfw_rp_flash_sector_read(off, buf);
}

static tfw_status_t write_sector(void *ctx, uint32_t off, const uint8_t *buf)
{
    tfw_status_t st = tfw_rp_flash_sector_write(off, buf);

    (void)ctx;
    /* The whole sector, not only the data's span: the erase took the bytes
     * the write keeps as well. */
    if (st == TFW_OK && !tfw_rp_flash_sector_holds(off, buf)) {
        st = TFW_ERR_INTERNAL;
    }
    return st;
}

static const struct tfw_flash_overlay overlay = {
    TFW_RP_XIP_BASE, TFW_RP_FLASH_SECTOR, sector, read_sector, write_sector, NULL
};

tfw_status_t tfw_rp_flash_update(uint32_t addr, const uint8_t *data, uint32_t len,
                                 uint32_t flash_end)
{
    if (addr < TFW_RP_XIP_BASE || addr > flash_end || len > flash_end - addr) {
        return TFW_ERR_RANGE;
    }
    return tfw_flash_overlay_update(&overlay, addr, data, len);
}
