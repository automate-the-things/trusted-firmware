/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * What OTA_END holds the trailer against in an MCUboot image: its length, its
 * security counter and its header's version (#1692).
 *
 * The layout is that of MCUboot v2.4.0, the version TF-M v2.3.1 pins, in
 * boot/bootutil/include/bootutil/image.h (struct image_header, struct
 * image_version, struct image_tlv_info, struct image_tlv). Every field is
 * little endian:
 *
 *   [header][payload][protected TLV area][TLV area]
 *
 * The payload starts at the header's size, which may be more than the bytes
 * the header uses. An area is its magic, its total length with these four
 * bytes, and its entries; an entry is its type, the length of its data, and
 * the data. Only the protected area is signed, and only its security counter
 * is MCUboot's.
 */
#ifndef TFW_MCUBOOT_IMAGE_H
#define TFW_MCUBOOT_IMAGE_H

#include <stdint.h>

#include "tfw/status.h"

/* The header: the bytes it uses, and the fields read here. */
#define TFW_MCUBOOT_HDR_LEN       32u
#define TFW_MCUBOOT_HDR_MAGIC     0u    /* u32 */
#define TFW_MCUBOOT_HDR_SIZE      8u    /* u16, the payload's offset */
#define TFW_MCUBOOT_HDR_PROT_SIZE 10u   /* u16, the protected area's total */
#define TFW_MCUBOOT_HDR_IMG_SIZE  12u   /* u32, the payload's length */
#define TFW_MCUBOOT_HDR_VERSION   20u   /* major u8, minor u8, revision u16 */
#define TFW_MCUBOOT_HDR_BUILD     24u   /* u32, the version's build number */
#define TFW_MCUBOOT_MAGIC         0x96F3B83Dul

/* An area's or an entry's first four bytes: two u16. */
#define TFW_MCUBOOT_TLV_LEN        4u
#define TFW_MCUBOOT_TLV_MAGIC      0x6907u
#define TFW_MCUBOOT_TLV_PROT_MAGIC 0x6908u
#define TFW_MCUBOOT_TLV_SEC_CNT    0x50u   /* u32 */

typedef struct {
    uint32_t len;       /* from the header to the end of the TLV area */
    uint32_t counter;   /* the security counter */
    uint32_t version;   /* the header's version, as TFW_MCUBOOT_NUMBER */
} tfw_mcuboot_image_t;

/* An MCUboot version as the one number an update is known by. */
#define TFW_MCUBOOT_NUMBER(major, minor, revision) \
    (((uint32_t)(major) << 24) | ((uint32_t)(minor) << 16) | (uint32_t)(revision))

/*
 * Reads the image whose first TFW_MCUBOOT_HDR_LEN bytes are at hdr, and whose
 * bytes from offset tail_at on are the tail_len at tail. More than the image
 * may follow in the tail.
 *
 * With *out untouched, TFW_ERR_CRYPTO for a header or an area that is
 * malformed, for areas not wholly in the tail, and for an image without a
 * security counter; TFW_ERR_PROTECTED_REGION for an image that reads but has a
 * build number other than 0, which the one number cannot hold.
 */
tfw_status_t tfw_mcuboot_read(const uint8_t *hdr, const uint8_t *tail, uint32_t tail_at,
                              uint32_t tail_len, tfw_mcuboot_image_t *out);

#endif /* TFW_MCUBOOT_IMAGE_H */
