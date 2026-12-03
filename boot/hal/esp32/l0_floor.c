/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32 layer 0's software anti-rollback floor: the two-copy floor record,
 * the version check and the raise at confirm, over the rules in boot_image.c.
 * The wiring slice gates check_slot in boot_l0.c against
 * tfw_l0_floor_in_force(tfw_l0_floor_load(a, b)) in place of the eFuse secure
 * version, and has the trial settle call tfw_l0_floor_settle and write both
 * record copies when the floor moves.
 */
#include "l0_floor.h"
#include "l0_gate.h"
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
		/* A damaged copy was written once: never read it as a fresh device. */
		if (sa != TFW_ERR_NOT_PROVISIONED || sb != TFW_ERR_NOT_PROVISIONED)
			return TFW_ERR_CRC;
		*floor = 0;
		return TFW_ERR_NOT_PROVISIONED;
	}
	*floor = fa > fb ? fa : fb;
	return TFW_OK;
}

tfw_status_t tfw_l0_floor_in_force(uint32_t soft, uint32_t *out)
{
#if TFW_L0_FUSE_FLOOR
	uint32_t fuse = 0;
	tfw_status_t st = tfw_l0_fuse_floor_read(&fuse);

	if (st != TFW_OK)
		return st;
	*out = fuse > soft ? fuse : soft;
#else
	*out = soft;
#endif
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

/* The software floor from the HAL's two copies; both erased is floor 0. */
static tfw_status_t stored_floor(uint8_t a[TFW_L0_FLOOR_LEN], uint8_t b[TFW_L0_FLOOR_LEN],
                                 uint32_t *soft)
{
	tfw_status_t st = tfw_l0_floor_read(a, b);

	if (st != TFW_OK)
		return st;
	st = tfw_l0_floor_load(a, b, soft);
	return st == TFW_ERR_NOT_PROVISIONED ? TFW_OK : st;
}

tfw_status_t tfw_l0_floor_now(uint32_t *floor)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN];
	uint32_t soft = 0;
	tfw_status_t st = stored_floor(a, b, &soft);

	if (st != TFW_OK)
		return st;
	return tfw_l0_floor_in_force(soft, floor);
}

tfw_status_t tfw_l0_floor_commit(int confirmed, uint32_t version)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN], rec[TFW_L0_FLOOR_LEN];
	uint32_t floor = 0, next = 0, fa = 0, fb = 0, back = 0;
	uint8_t copy;
	tfw_status_t st = stored_floor(a, b, &floor);

	if (st != TFW_OK)
		return st;
	st = tfw_l0_floor_settle(confirmed, version, floor, &next);
	if (st != TFW_OK || next == floor)
		return st;
	/* Never erase the higher valid copy: a cut mid-write must leave it. */
	if (tfw_l0_floor_parse(a, &fa) == TFW_OK &&
	    (tfw_l0_floor_parse(b, &fb) != TFW_OK || fa >= fb))
		copy = 1u;
	else
		copy = 0u;
	tfw_l0_floor_record(next, rec);
	st = tfw_l0_floor_write(copy, rec);
	if (st != TFW_OK)
		return st;
	st = tfw_l0_floor_read(a, b);
	if (st != TFW_OK)
		return st;
	if (tfw_l0_floor_parse(copy ? b : a, &back) != TFW_OK || back != next)
		return TFW_ERR_CRC;
	return TFW_OK;
}
