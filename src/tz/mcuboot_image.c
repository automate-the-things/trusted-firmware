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

/* The first security counter of the area at p, the one MCUboot takes. */
static bool find_counter(const uint8_t *p, uint32_t total, uint32_t *out)
{
    uint32_t at = TFW_MCUBOOT_TLV_LEN;

    while (total - at >= TFW_MCUBOOT_TLV_LEN) {
        uint16_t type = tfw_boot_rd_u16(&p[at]);
        uint16_t len  = tfw_boot_rd_u16(&p[at + 2u]);

        at += TFW_MCUBOOT_TLV_LEN;
        if (len > total - at) {
            return false;
        }
        if (type == TFW_MCUBOOT_TLV_SEC_CNT) {
            if (len != sizeof *out) {
                return false;
            }
            *out = tfw_boot_rd_u32(&p[at]);
            return true;
        }
        at += len;
    }
    return false;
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
        !find_counter(&tail[at], prot, &counter)) {
        return TFW_ERR_CRYPTO;
    }
    at += prot;
    rest = area_len(&tail[at], tail_len - at, TFW_MCUBOOT_TLV_MAGIC);
    if (rest == 0u) {
        return TFW_ERR_CRYPTO;
    }
    out->len     = tlv_at + prot + rest;
    out->counter = counter;
    return TFW_OK;
}
