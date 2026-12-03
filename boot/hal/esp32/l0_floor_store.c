/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32 layer 0's floor in flash: the two tfw_floor copies read and, at a
 * verified confirm, written through the boot HAL (l0_gate.h). Layer 0 only:
 * the application links l0_floor.c, the record's parser, and not this file,
 * so nothing in it can write the floor (#52).
 */
#include "l0_floor.h"
#include "l0_gate.h"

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
