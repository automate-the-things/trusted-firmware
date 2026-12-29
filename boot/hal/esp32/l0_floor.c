/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32 layer 0's software anti-rollback floor: the two-copy floor record,
 * the version check and the raise at confirm, over the rules in boot_image.c.
 * boot_l0.c gates the trailer's image_version against this floor, holds the
 * image's secure version apart from it (tfw_l0_secure_version_check), and its
 * trial settle calls tfw_l0_floor_commit (l0_floor_store.c), which writes one
 * copy when the floor rises (the lower or invalid one), and on the first raise,
 * or whenever only one copy is valid, the other copy as well. Portable and
 * flash-free: layer 0 and the application (src/hal/esp32/hal_ota.c) both link
 * it; the flash reads and writes are l0_floor_store.c's, layer 0's alone.
 */
#include "l0_floor.h"
#include "boot_image.h"
#include "crc16.h"

void tfw_l0_floor_record(uint32_t floor, uint8_t rec[TFW_L0_FLOOR_LEN])
{
	uint16_t crc;

	rec[0] = (uint8_t)TFW_L0_FLOOR_MAGIC;
	rec[TFW_L0_FLOOR_O_VER] = (uint8_t)floor;
	rec[TFW_L0_FLOOR_O_VER + 1u] = (uint8_t)(floor >> 8);
	rec[TFW_L0_FLOOR_O_VER + 2u] = (uint8_t)(floor >> 16);
	rec[TFW_L0_FLOOR_O_VER + 3u] = (uint8_t)(floor >> 24);
	crc = tfw_crc16(rec, (uint16_t)TFW_L0_FLOOR_O_CRC);
	rec[TFW_L0_FLOOR_O_CRC] = (uint8_t)crc;
	rec[TFW_L0_FLOOR_O_CRC + 1u] = (uint8_t)(crc >> 8);
}

/* Erased: every byte in the SPI flash erase state, never written. */
static int is_erased(const uint8_t rec[TFW_L0_FLOOR_LEN])
{
	unsigned i;

	for (i = 0; i < TFW_L0_FLOOR_LEN; i++) {
		if (rec[i] != 0xFFu)
			return 0;
	}
	return 1;
}

tfw_status_t tfw_l0_floor_parse(const uint8_t rec[TFW_L0_FLOOR_LEN], uint32_t *floor)
{
	uint16_t crc;

	if (is_erased(rec))
		return TFW_ERR_NOT_PROVISIONED;
	/* Written but not a floor (a damaged magic, another record): damaged. */
	if (rec[0] != (uint8_t)TFW_L0_FLOOR_MAGIC)
		return TFW_ERR_RANGE;
	crc = (uint16_t)(rec[TFW_L0_FLOOR_O_CRC] | ((uint16_t)rec[TFW_L0_FLOOR_O_CRC + 1u] << 8));
	if (crc != tfw_crc16(rec, (uint16_t)TFW_L0_FLOOR_O_CRC))
		return TFW_ERR_RANGE;
	*floor = (uint32_t)rec[TFW_L0_FLOOR_O_VER] |
	         ((uint32_t)rec[TFW_L0_FLOOR_O_VER + 1u] << 8) |
	         ((uint32_t)rec[TFW_L0_FLOOR_O_VER + 2u] << 16) |
	         ((uint32_t)rec[TFW_L0_FLOOR_O_VER + 3u] << 24);
	return TFW_OK;
}

tfw_status_t tfw_l0_floor_load(const uint8_t a[TFW_L0_FLOOR_LEN],
                               const uint8_t b[TFW_L0_FLOOR_LEN], uint32_t *floor)
{
	uint32_t fa = 0, fb = 0;
	tfw_status_t sa = tfw_l0_floor_parse(a, &fa);
	tfw_status_t sb = tfw_l0_floor_parse(b, &fb);

	if (sa != TFW_OK && sb != TFW_OK) {
		/*
		 * One copy erased and the other damaged is a cut first write:
		 * tfw_l0_floor_commit writes a first raise to A, reads it back,
		 * then to B, and never erases the only valid copy, so an erased
		 * copy exists only until a first raise has completed. No floor
		 * above 0 was ever in force: floor 0, as on a fresh device (and
		 * no weaker than erasing both). Both damaged cannot come from a
		 * cut: a floor was written and is lost, refuse. Nor can a valid
		 * A that later rots beside an erased B once the raise completed:
		 * B holds the floor then.
		 */
		if (sa != TFW_ERR_NOT_PROVISIONED && sb != TFW_ERR_NOT_PROVISIONED)
			return TFW_ERR_CRC;
		*floor = 0;
		return TFW_ERR_NOT_PROVISIONED;
	}
	*floor = fa > fb ? fa : fb;
	return TFW_OK;
}

tfw_status_t tfw_l0_secure_version_check(uint32_t secure_version, uint32_t image_version)
{
#if TFW_L0_FUSE_FLOOR
	uint32_t fuse = 0;
	tfw_status_t st = tfw_l0_fuse_floor_read(&fuse);

	if (st != TFW_OK)
		return st;
	st = tfw_boot_rollback_permit(secure_version, fuse);
	if (st != TFW_OK)
		return st;
#endif
	if (secure_version > image_version)
		return TFW_ERR_PROTECTED_REGION;
	return TFW_OK;
}

tfw_status_t tfw_l0_floor_check(uint32_t version, uint32_t floor)
{
	return tfw_boot_rollback_permit(version, floor);
}

tfw_status_t tfw_l0_floor_settle(int confirmed, uint32_t version, uint32_t floor,
                                 uint32_t *next)
{
	if (!confirmed) {
		*next = floor;
		return TFW_OK;
	}
	return tfw_boot_floor_advance(version, floor, next);
}
