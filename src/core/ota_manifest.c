/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * OTA_ACTIVATE's manifest check on AVR (owner ruling 121). tfw-boot verifies
 * the image's P-256 signature on every row; the SUIT subset's checks run here,
 * in the application, before the MARK is written -- the split the 2560's
 * bootloader budget forced (docs/ota/engineering.md).
 *
 * The stream carries the envelope after the image, in the padding before the
 * trailer: a little-endian u16 length, then the envelope. It is the layout the
 * ESP32's layer 0 reads after its trailer (boot/hal/esp32/l0_gate.c), and
 * tfw-boot's copy leaves that padding erased in the region (boot/boot_stage.c).
 * The checks are src/core/suit.c's, the one reader both call.
 */
#include "tfw/config.h"
#include "boot_image.h"
#include "ota_stage.h"
#include "ota_store.h"
#include "suit.h"

/* 1 on the FRDM-IMX95 M7 (its profile.mk): no tfw-boot, so OTA_ACTIVATE's
 * manifest check is the M7's whole install-time gate (#1440 slice 11). */
#ifndef TFW_OTA_GATE_IMX95
#define TFW_OTA_GATE_IMX95 0
#endif
#if TFW_OTA_GATE_IMX95
#include "ota_gate_imx95.h"
#endif

/* In pieces: the store moves at most TFW_STORE_CHUNK bytes a read. */
static tfw_status_t get(uint32_t at, uint8_t *buf, uint16_t len)
{
    uint16_t     off;
    uint16_t     k;
    tfw_status_t st = TFW_OK;

    for (off = 0u; off < len && st == TFW_OK; off = (uint16_t)(off + k)) {
        k = (uint16_t)(len - off);
        if (k > TFW_STORE_CHUNK) {
            k = TFW_STORE_CHUNK;
        }
        st = tfw_store_read(at + off, &buf[off], (uint8_t)k);
    }
    return st;
}

tfw_status_t tfw_ota_manifest(tfw_boot_platform_t *p)
{
    uint8_t            buf[TFW_SUIT_ENVELOPE_MAX];
#if TFW_OTA_GATE_IMX95
    uint8_t            raw[TFW_BOOT_TRAILER_LEN];
#else
    uint8_t           *raw = buf;
#endif
    uint8_t            digest[TFW_BOOT_MEASURE_LEN];
    tfw_boot_trailer_t tr;
    uint32_t           tot;
    uint32_t           at;
    uint32_t           room;
    uint16_t           len;
    tfw_status_t       st;

    st = tfw_stage_session(&tot, digest);
    if (st != TFW_OK) {
        return st;
    }
    /* OTA_END checked this trailer; the buffer holds it before the envelope. */
    st = get(((uint32_t)TFW_OTA_STORE_STAGE_ADDR) + tot - TFW_BOOT_TRAILER_LEN,
             raw, (uint16_t)TFW_BOOT_TRAILER_LEN);
    if (st == TFW_OK) {
        st = tfw_boot_trailer_parse(raw, &tr);
    }
    if (st != TFW_OK) {
        return st;
    }
    /* OTA_END's bound (ota_stage.c verify()), re-checked before the subtraction. */
    if (tr.image_len > tot - TFW_BOOT_TRAILER_LEN || tot - TFW_BOOT_TRAILER_LEN - tr.image_len < 2u) {
        return TFW_ERR_RANGE;
    }
    room = tot - TFW_BOOT_TRAILER_LEN - tr.image_len;
    at   = ((uint32_t)TFW_OTA_STORE_STAGE_ADDR) + tr.image_len;
    st = get(at, buf, 2u);
    if (st != TFW_OK) {
        return st;
    }
    len = (uint16_t)(buf[0] | ((uint16_t)buf[1] << 8));
    /* Erased padding reads 0xFFFF: no envelope is a refusal, as on the ESP32. */
    if (len == 0u || len > TFW_SUIT_ENVELOPE_MAX || len > room - 2u) {
        return TFW_ERR_RANGE;
    }
    st = get(at + 2u, buf, len);
    if (st != TFW_OK) {
        return st;
    }
#if TFW_OTA_GATE_IMX95
    /* No tfw-boot checks this trailer at the next reset (#1440 O6 (a), AHAB
     * alone): the running M7 checks board id 0x41, the SUIT gate and the
     * trailer's signature under the pinned image key here, before
     * OTA_ACTIVATE's tfw_stage_authorize writes anything. */
    return tfw_imx95_ota_gate(p, raw, digest, tr.image_len, buf, len);
#else
    return tfw_suit_gate(p, &tr, digest, tr.image_len, buf, len);
#endif
}
