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

/*
 * Writes `floor` to copy `copy` and reads both copies back into a and b.
 * A read-back read that fails is retried once (the write may well have
 * landed); failing twice is TFW_L0_FLOOR_UNVERIFIED, never a plain error, so
 * the caller does not take a floor that may have risen for one that did not.
 */
static tfw_status_t put_copy(uint8_t copy, uint32_t floor, uint8_t a[TFW_L0_FLOOR_LEN],
                             uint8_t b[TFW_L0_FLOOR_LEN])
{
	uint8_t rec[TFW_L0_FLOOR_LEN];
	uint32_t back = 0;
	tfw_status_t st;

	tfw_l0_floor_record(floor, rec);
	st = tfw_l0_floor_write(copy, rec);
	if (st != TFW_OK)
		return st;
	if (tfw_l0_floor_read(a, b) != TFW_OK && tfw_l0_floor_read(a, b) != TFW_OK)
		return TFW_L0_FLOOR_UNVERIFIED;
	if (tfw_l0_floor_parse(copy ? b : a, &back) != TFW_OK || back != floor)
		return TFW_ERR_CRC;
	return TFW_OK;
}

tfw_status_t tfw_l0_floor_commit(int confirmed, uint32_t version)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN];
	uint32_t floor = 0, next = 0, fa = 0, fb = 0;
	int va, vb;
	tfw_status_t st = stored_floor(a, b, &floor);

	if (st != TFW_OK)
		return st;
	st = tfw_l0_floor_settle(confirmed, version, floor, &next);
	if (st != TFW_OK || !confirmed)
		return st;
	if (next != floor) {
		uint8_t copy;

		/* Never erase the higher valid copy: a cut mid-write must leave it. */
		if (tfw_l0_floor_parse(a, &fa) == TFW_OK &&
		    (tfw_l0_floor_parse(b, &fb) != TFW_OK || fa >= fb))
			copy = 1u;
		else
			copy = 0u;
		st = put_copy(copy, next, a, b);
		if (st != TFW_OK)
			return st;
	}
	/*
	 * One copy left unwritten beside the floor: the first raise (A landed,
	 * B still erased), a cut between its two writes, or a record a one-copy
	 * commit (#1388) left. Write the other copy too, so a later fault in
	 * either copy finds the floor in the other and never reads floor 0.
	 * The floor is already in force in the valid copy: this write's failure
	 * is not the commit's, and the next confirmed settle writes it again.
	 */
	va = tfw_l0_floor_parse(a, &fa) == TFW_OK;
	vb = tfw_l0_floor_parse(b, &fb) == TFW_OK;
	if (next != 0u && va != vb)
		(void)put_copy(va ? 1u : 0u, next, a, b);
	return TFW_OK;
}
