/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The read-modify-write tfw-boot's flash writes go through on the MCXN947
 * (mcxn_flash.h): flash_overlay.h's, over 8 KiB sectors and the boot ROM's
 * flash driver as the caller hands it in. The bounds check, the erase and
 * program, and the read-back are here. No register and no ROM address, so the
 * host test links this file as it is.
 */

#include <stdint.h>
#include <string.h>

#include "../flash_overlay.h"
#include "mcxn_flash.h"

#define ROM_SUCCESS 0

/* One sector, in SRAM: flash_program takes its source from here. */
static uint8_t sector[TFW_MCXN_FLASH_SECTOR];

tfw_status_t tfw_mcxn_flash_sector(const tfw_mcxn_flash_api_t *api,
                                   tfw_mcxn_flash_config_t *config,
                                   uint32_t off, uint8_t *src)
{
    uint32_t start;

    if ((off & (TFW_MCXN_FLASH_SECTOR - 1u)) != 0u) {
        return TFW_ERR_RANGE;
    }
    /* The driver's own addresses: the flash from its block's base, as the
     * SDK's examples take it from kFLASH_PropertyPflashBlockBaseAddr. */
    start = config->pflash_block_base + off;
    if (api->flash_erase(config, start, TFW_MCXN_FLASH_SECTOR,
                         TFW_MCXN_ROM_ERASE_KEY) != ROM_SUCCESS ||
        api->flash_program(config, start, src, TFW_MCXN_FLASH_SECTOR) != ROM_SUCCESS) {
        return TFW_ERR_INTERNAL;
    }
    return TFW_OK;
}

/* The flash the overlay's callbacks work on. */
struct part {
    const tfw_mcxn_flash_api_t *api;
    const uint8_t *flash;
    tfw_mcxn_flash_config_t config;
};

static void read_sector(void *ctx, uint32_t off, uint8_t *buf)
{
    const struct part *p = ctx;

    memcpy(buf, &p->flash[off], TFW_MCXN_FLASH_SECTOR);
}

static tfw_status_t write_sector(void *ctx, uint32_t off, const uint8_t *buf)
{
    struct part *p = ctx;
    /* buf is sector; the driver's source pointer is not const. */
    tfw_status_t st = tfw_mcxn_flash_sector(p->api, &p->config, off, sector);

    /* The whole sector reads back as it was with the data merged in, not only
     * the data's span. */
    if (st == TFW_OK && memcmp(&p->flash[off], buf, TFW_MCXN_FLASH_SECTOR) != 0) {
        st = TFW_ERR_INTERNAL;
    }
    return st;
}

tfw_status_t tfw_mcxn_flash_update(const tfw_mcxn_flash_api_t *api, const uint8_t *flash,
                                   uint32_t flash_end, uint32_t addr,
                                   const uint8_t *data, uint32_t len)
{
    struct part p;
    const struct tfw_flash_overlay overlay = {
        TFW_MCXN_FLASH_BASE, TFW_MCXN_FLASH_SECTOR, sector, read_sector, write_sector, &p
    };

    if (addr < TFW_MCXN_FLASH_BASE || addr > flash_end || len > flash_end - addr) {
        return TFW_ERR_RANGE;
    }
    if (len == 0u) {
        return TFW_OK;
    }
    memset(&p, 0, sizeof p);
    p.api   = api;
    p.flash = flash;
    if (api->flash_init(&p.config) != ROM_SUCCESS ||
        p.config.pflash_sector_size != TFW_MCXN_FLASH_SECTOR) {
        return TFW_ERR_INTERNAL;
    }
    return tfw_flash_overlay_update(&overlay, addr, data, len);
}
