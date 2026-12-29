/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#include <stdbool.h>

#include "boot_platform.h"
#include "mcuboot_image.h"

/* The total length of the area at p, or 0 when it is not one of this magic
 * that ends within left. */
static uint32_t area_len(const uint8_t *p, uint32_t left, uint16_t magic)
{
    uint32_t total;

    if (left < TFW_MCUBOOT_TLV_LEN || tfw_boot_rd_u16(p) != magic) {
        return 0u;
    }
    total = tfw_boot_rd_u16(&p[2]);
    return total >= TFW_MCUBOOT_TLV_LEN && total <= left ? total : 0u;
}

/* Whether the entries of the area at p end where it does. *counter is the
 * offset of its first security counter, the one MCUboot takes, or 0. */
static bool walk(const uint8_t *p, uint32_t total, uint32_t *counter)
{
    uint32_t at = TFW_MCUBOOT_TLV_LEN;

    *counter = 0u;
    while (at != total) {
        uint32_t len;

        if (total - at < TFW_MCUBOOT_TLV_LEN) {
            return false;
        }
        len = TFW_MCUBOOT_TLV_LEN + (uint32_t)tfw_boot_rd_u16(&p[at + 2u]);
        if (len > total - at) {
            return false;
        }
        if (*counter == 0u && tfw_boot_rd_u16(&p[at]) == TFW_MCUBOOT_TLV_SEC_CNT) {
            *counter = at;
        }
        at += len;
    }
    return true;
}

tfw_status_t tfw_mcuboot_read(const uint8_t *hdr, const uint8_t *tail, uint32_t tail_at,
                              uint32_t tail_len, tfw_mcuboot_image_t *out)
{
    uint32_t hdr_size = tfw_boot_rd_u16(&hdr[TFW_MCUBOOT_HDR_SIZE]);
    uint32_t img_size = tfw_boot_rd_u32(&hdr[TFW_MCUBOOT_HDR_IMG_SIZE]);
    uint32_t tlv_at   = hdr_size + img_size;
    uint32_t at;
    uint32_t prot;
    uint32_t rest;
    uint32_t counter;
    uint32_t unsigned_counter;
    uint32_t value;

    if (tfw_boot_rd_u32(&hdr[TFW_MCUBOOT_HDR_MAGIC]) != TFW_MCUBOOT_MAGIC ||
        hdr_size < TFW_MCUBOOT_HDR_LEN || tlv_at < img_size) {
        return TFW_ERR_CRYPTO;
    }
    /* Areas that start before the tail wrap here to an offset past its end. */
    at = tlv_at - tail_at;
    if (at > tail_len) {
        return TFW_ERR_CRYPTO;
    }
    prot = area_len(&tail[at], tail_len - at, TFW_MCUBOOT_TLV_PROT_MAGIC);
    if (prot == 0u || prot != tfw_boot_rd_u16(&hdr[TFW_MCUBOOT_HDR_PROT_SIZE]) ||
        !walk(&tail[at], prot, &counter) || counter == 0u ||
        tfw_boot_rd_u16(&tail[at + counter + 2u]) != sizeof value) {
        return TFW_ERR_CRYPTO;
    }
    value = tfw_boot_rd_u32(&tail[at + counter + TFW_MCUBOOT_TLV_LEN]);
    at += prot;
    /* Its entries are held to its end too; a counter there is not signed. */
    rest = area_len(&tail[at], tail_len - at, TFW_MCUBOOT_TLV_MAGIC);
    if (rest == 0u || !walk(&tail[at], rest, &unsigned_counter)) {
        return TFW_ERR_CRYPTO;
    }
    if (tfw_boot_rd_u32(&hdr[TFW_MCUBOOT_HDR_BUILD]) != 0u) {
        return TFW_ERR_PROTECTED_REGION;
    }
    out->len     = tlv_at + prot + rest;
    out->counter = value;
    out->version = TFW_MCUBOOT_NUMBER(hdr[TFW_MCUBOOT_HDR_VERSION],
                                      hdr[TFW_MCUBOOT_HDR_VERSION + 1u],
                                      tfw_boot_rd_u16(&hdr[TFW_MCUBOOT_HDR_VERSION + 2u]));
    return TFW_OK;
}
