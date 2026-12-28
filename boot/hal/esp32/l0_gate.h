/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ES256 gate of the ESP32 layer 0: trailer v1 and the SUIT manifest after
 * an image ESP-IDF has already verified (docs/multi-arch/esp32-p4-design.md
 * section 2.2). Portable C over the boot HAL's flash and NVM reads, so the host tests
 * run it against the mock HAL; boot_l0.c calls it with what esp_image_verify
 * returned.
 *
 * A separate evaluation rather than boot/boot_policy.c's tfw_boot_evaluate_at:
 * that one reads the trailer at the fixed TFW_BOOT_TRAILER_ADDR and measures
 * the image itself, where on ESP32 the trailer follows the image and ESP-IDF
 * has measured it. Both call the same primitives, and boot_policy.c is
 * unchanged for AVR.
 */
#ifndef TFW_BOOT_L0_GATE_H
#define TFW_BOOT_L0_GATE_H

#include <stdint.h>
#include "tfw/boot.h"
#include "tfw/status.h"
#include "l0_floor.h"

/*
 * The tfw_floor partition (TFW_BOOT_FLOOR_COPY_SPAN): copy A at byte 0 of its
 * first sector, copy B at byte 0 of its second. Reads both copies; a missing
 * partition is TFW_ERR_CRC, never floor 0.
 */
tfw_status_t tfw_l0_floor_read(uint8_t a[TFW_L0_FLOOR_LEN], uint8_t b[TFW_L0_FLOOR_LEN]);

/* Erases copy `copy`'s sector (0 = A, 1 = B), then writes `rec` at its start. */
tfw_status_t tfw_l0_floor_write(uint8_t copy, const uint8_t rec[TFW_L0_FLOOR_LEN]);

/*
 * The image at flash offset `base`, in a slot of `slot_size` bytes. `esp_len`
 * is the image's length up to and including ESP-IDF's appended SHA-256, and
 * `image_digest` is that SHA-256 -- esp_image_verify's image_digest, the
 * measurement. The trailer is read at base + esp_len.
 *
 * In order: the trailer parsed (TFW_ERR_UNSUPPORTED, TFW_ERR_CRYPTO or
 * TFW_ERR_RANGE from tfw_boot_trailer_parse), bound to TFW_BOARD_ID
 * (TFW_ERR_UNSUPPORTED), its version against `floor`
 * (TFW_ERR_PROTECTED_REGION), its measurement and length against the image
 * (TFW_ERR_CRYPTO), the image key against the pin in the platform block
 * (TFW_ERR_NOT_PROVISIONED; a block that does not parse, or cannot be read,
 * gives tfw_boot_platform_parse's or the NVM read's status), then the ES256
 * signature over the signed span (TFW_ERR_CRYPTO), then the SUIT envelope after
 * the trailer through src/core/suit.c's tfw_suit_gate, held against the image
 * and the trailer: a length of 0, past TFW_SUIT_ENVELOPE_MAX or past the slot
 * (erased flash among them) is TFW_ERR_RANGE, and the rest is tfw_suit_gate's
 * -- signature or digest TFW_ERR_CRYPTO, vendor, class or board
 * TFW_ERR_UNSUPPORTED, size TFW_ERR_RANGE, a sequence that is not the
 * trailer's version or is below the platform block's rollback floor
 * TFW_ERR_PROTECTED_REGION. A trailer that does not fit the
 * slot is TFW_ERR_RANGE before anything is read. TFW_OK fills *out; a refusal
 * may have filled it too, and the caller boots nothing on one.
 */
tfw_status_t tfw_l0_gate(uint32_t base, uint32_t slot_size, uint32_t esp_len,
                         const uint8_t image_digest[TFW_BOOT_MEASURE_LEN],
                         uint32_t floor, tfw_boot_trailer_t *out);

/*
 * OTA_ACTIVATE's authorization for the image whose trailer tfw_l0_gate just
 * passed: `rec` is the TFW_BOOT_AUTH_LEN-byte record from the tfw_auth
 * partition (include/tfw/boot.h). TFW_OK when its signature verifies with the
 * image key over the Sig_structure for tr's measurement and version and the
 * record's mode; TFW_ERR_AUTH_REQUIRED for no record (the magic absent), a
 * mode past 1, or a signature that does not verify.
 */
tfw_status_t tfw_l0_authorized(const tfw_boot_trailer_t *tr, const uint8_t rec[TFW_BOOT_AUTH_LEN]);

/* The record from the tfw_auth partition, in the bootloader
 * (boot_hal_esp32.c): TFW_ERR_AUTH_REQUIRED with no such partition. */
tfw_status_t tfw_l0_auth_read(uint8_t rec[TFW_BOOT_AUTH_LEN]);

/*
 * OTA_CONFIRM's request (#618, owner q316 b) for the trial image whose slot
 * tfw_l0_gate just passed: `rec` is the TFW_BOOT_CONFIRM_LEN-byte record from
 * tfw_auth at TFW_BOOT_AUTH_CONFIRM_AT (include/tfw/boot.h). TFW_OK when its
 * magic and CRC check, it names this measurement's first 8 bytes, and its
 * signature verifies with the image key over tfw_boot_cose_confirm for this
 * measurement and version; TFW_ERR_AUTH_REQUIRED otherwise.
 */
tfw_status_t tfw_l0_confirmed(const uint8_t measurement[TFW_BOOT_MEASURE_LEN], uint32_t version,
                              const uint8_t rec[TFW_BOOT_CONFIRM_LEN]);

/* Board HAL (boot_hal_esp32.c). The confirm request from tfw_auth at
 * TFW_BOOT_AUTH_CONFIRM_AT: TFW_ERR_AUTH_REQUIRED with no such partition,
 * TFW_ERR_RANGE when the partition is too short to hold it. */
tfw_status_t tfw_l0_confirm_read(uint8_t rec[TFW_BOOT_CONFIRM_LEN]);

/* Ends a trial: erases the tfw_auth sector, once, and only when its activate
 * record or its confirm request is there, so an ordinary boot wears nothing. */
void tfw_l0_auth_clear(void);

/* Rewrites one otadata entry: erases the sector at `offset` and writes `len`
 * (at most 32) bytes of `entry` at its start, encrypted when flash encryption
 * is on, as ESP-IDF's own otadata write. TFW_ERR_RANGE for an offset off a
 * sector or a longer entry, TFW_ERR_INTERNAL for a failed erase or write. */
tfw_status_t tfw_l0_otadata_write(uint32_t offset, const uint8_t *entry, uint32_t len);

#endif /* TFW_BOOT_L0_GATE_H */
