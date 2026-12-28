/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32 layer 0's software anti-rollback floor (#52, SPEC ota: "an
 * anti-rollback floor, advanced at confirm, stops any update from lowering
 * the security version"). Portable: no ESP-IDF include, no flash access, no
 * fuse call.
 */
#ifndef TFW_BOOT_L0_FLOOR_H
#define TFW_BOOT_L0_FLOOR_H

#include <stdint.h>
#include "tfw/status.h"

/*
 * The fuse-backed floor (the ESP32's eFuse secure version) is a number of its
 * own beside the software floor: the image's secure_version is held against
 * it only when a build sets TFW_L0_FUSE_FLOOR=1. It is OFF by default; with it
 * off nothing in layer 0 reads or writes a fuse for the floor.
 */
#ifndef TFW_L0_FUSE_FLOOR
#define TFW_L0_FUSE_FLOOR 0
#endif

#if TFW_L0_FUSE_FLOOR
/* Board HAL, read only: the fuse-backed floor. Only a flag-on build calls it. */
tfw_status_t tfw_l0_fuse_floor_read(uint32_t *out);
#endif

/*
 * The floor record, written by layer 0 when it settles a confirmed trial: the
 * floor is kept in the confirm record (owner ruling 316 b). Two copies, so one
 * torn write never loses it; the record's home in flash is the wiring slice's.
 *
 *   [magic 0xF1][floor u32 LE][CRC16 LE (tfw_crc16) of the 5 bytes before]
 */
#define TFW_L0_FLOOR_MAGIC 0xF1u
#define TFW_L0_FLOOR_O_VER 1u
#define TFW_L0_FLOOR_O_CRC 5u
#define TFW_L0_FLOOR_LEN   7u

/* Builds the record that holds `floor`. */
void tfw_l0_floor_record(uint32_t floor, uint8_t rec[TFW_L0_FLOOR_LEN]);

/*
 * Reads one record copy. TFW_OK and *floor; TFW_ERR_NOT_PROVISIONED only when
 * the record is erased, every one of its TFW_L0_FLOOR_LEN bytes 0xFF (the SPI
 * flash erase state); TFW_ERR_RANGE for anything else that does not parse: the
 * magic with a CRC that does not match (torn), or a first byte that is not the
 * magic (a damaged magic, or another record). *floor is left untouched on any
 * error.
 */
tfw_status_t tfw_l0_floor_parse(const uint8_t rec[TFW_L0_FLOOR_LEN], uint32_t *floor);

/*
 * The floor from both copies: the higher of the copies that parse, TFW_OK.
 * When both copies are erased (every byte 0xFF), *floor = 0 and
 * TFW_ERR_NOT_PROVISIONED (a fresh device: the caller logs it and gates
 * against 0). One copy erased and the other damaged is the same: only a cut
 * first write leaves it (tfw_l0_floor_commit never erases the only valid copy,
 * so after the first write lands a valid copy survives every cut), and no
 * floor above 0 was ever in force. When both copies are damaged (not erased),
 * a floor was written and is lost: TFW_ERR_CRC with *floor untouched, and the
 * caller boots nothing (fail closed).
 *
 * The floor record's home must be erased (0xFF) before its first write and
 * hold nothing but floor records.
 */
tfw_status_t tfw_l0_floor_load(const uint8_t a[TFW_L0_FLOOR_LEN],
                               const uint8_t b[TFW_L0_FLOOR_LEN], uint32_t *floor);

/*
 * The image's secure_version, ESP-IDF's anti-rollback number, apart from the
 * software floor, which holds image_version alone. TFW_ERR_PROTECTED_REGION
 * when it is above the trailer's image_version: the eFuse would then rise past
 * what the signed trailer names. Flag on, also when it is below the fuse
 * floor, read by the board HAL's read-only tfw_l0_fuse_floor_read, declared
 * above and defined in boot_hal_esp32.c over esp_efuse_read_secure_version; a
 * failed fuse read is returned (fail closed: the caller boots nothing).
 */
tfw_status_t tfw_l0_secure_version_check(uint32_t secure_version, uint32_t image_version);

/* The image's security version against the floor: TFW_OK, or TFW_ERR_PROTECTED_REGION below it. */
tfw_status_t tfw_l0_floor_check(uint32_t version, uint32_t floor);

/*
 * The floor after a trial settles. Not confirmed: *next = floor (the floor
 * never moves on an unconfirmed or rolled-back trial). Confirmed: raised to
 * `version`, never lowered; a step past TFW_BOOT_FLOOR_MAX_STEP is
 * TFW_ERR_RANGE with *next untouched. The caller writes a record only when
 * *next != floor.
 */
tfw_status_t tfw_l0_floor_settle(int confirmed, uint32_t version, uint32_t floor,
                                 uint32_t *next);

/*
 * The floor layer 0 gates image_version with: both copies read through the HAL
 * (tfw_l0_floor_read, l0_gate.h), then tfw_l0_floor_load. Both copies erased
 * is floor 0 and TFW_OK; a damaged record or a missing partition is the HAL's
 * or the load's error with *floor untouched, and the caller boots nothing
 * (decision 8).
 */
tfw_status_t tfw_l0_floor_now(uint32_t *floor);

/*
 * Written, but the read-back read failed twice: the floor may or may not have
 * risen, so the caller neither marks the image valid nor ends the trial, and
 * the next reset settles it again (boot_l0.c settle_trial).
 */
#define TFW_L0_FLOOR_UNVERIFIED TFW_ERR_BUSY

/*
 * The floor at a settled trial: tfw_l0_floor_settle against the stored floor;
 * when it rises, the new record goes to the copy that is not the higher valid
 * one, is read back, and TFW_OK only when that copy parses to the new floor.
 * A read-back read that fails is retried once; failing again is
 * TFW_L0_FLOOR_UNVERIFIED.
 * Then, confirmed, a floor above 0 with only one copy that parses is written
 * to the other copy too: the first raise writes A, reads it back, then B, so
 * one erased copy beside a valid one exists only until a first raise has
 * completed, and a copy that rots later finds the other still there. That
 * second write's failure is not the commit's: the floor is already in force
 * in the first copy, and the next confirmed settle writes it again.
 * Not confirmed, or a version at or below the floor with both copies valid:
 * nothing is written, TFW_OK.
 * The caller marks the image valid only on TFW_OK.
 */
tfw_status_t tfw_l0_floor_commit(int confirmed, uint32_t version);

#endif /* TFW_BOOT_L0_FLOOR_H */
