/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32 layer 0's software anti-rollback floor, boot/hal/esp32/l0_floor.c:
 * the two-copy, CRC-checked floor record, the image's security version checked
 * against it, the floor raised only when a trial is confirmed, and the
 * fuse-backed floor held beside it only when TFW_L0_FUSE_FLOOR is 1.
 *
 * Built twice by mk/boot.mk: test_boot_l0_floor with the flag off (the
 * default) and test_boot_l0_floor_fuse with -DTFW_L0_FUSE_FLOOR=1.
 */
#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "l0_floor.h"
#include "boot_image.h"
#include "crc16.h"
#include "boot_hal_mock.h"

#define SENTINEL 0xA5A5A5A5u

#if TFW_L0_FUSE_FLOOR
/* The board HAL's read-only fuse floor reader, stubbed: no fuse is read. */
static uint32_t fuse_val;
static tfw_status_t fuse_st;
static unsigned fuse_reads;

tfw_status_t tfw_l0_fuse_floor_read(uint32_t *out);

tfw_status_t tfw_l0_fuse_floor_read(uint32_t *out)
{
	fuse_reads++;
	if (fuse_st != TFW_OK)
		return fuse_st;
	*out = fuse_val;
	return TFW_OK;
}
#endif

void setUp(void)
{
	tfw_boot_mock_reset();
#if TFW_L0_FUSE_FLOOR
	fuse_val = 0;
	fuse_st = TFW_OK;
	fuse_reads = 0;
#endif
}

void tearDown(void)
{
}

static void rec_with(uint32_t floor, uint8_t rec[TFW_L0_FLOOR_LEN])
{
	tfw_l0_floor_record(floor, rec);
}

static void erased(uint8_t rec[TFW_L0_FLOOR_LEN])
{
	memset(rec, 0xFF, TFW_L0_FLOOR_LEN);
}

static void test_a_record_round_trips_its_floor(void)
{
	uint8_t rec[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;
	const uint8_t head[5] = { 0xF1, 0x07, 0x00, 0x00, 0x00 };
	uint16_t crc = tfw_crc16(head, 5);

	rec_with(7, rec);
	TEST_ASSERT_EQUAL_UINT8_ARRAY(head, rec, 5);
	TEST_ASSERT_EQUAL_HEX8(crc & 0xFFu, rec[TFW_L0_FLOOR_O_CRC]);
	TEST_ASSERT_EQUAL_HEX8(crc >> 8, rec[TFW_L0_FLOOR_O_CRC + 1]);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_UINT32(7, floor);

	rec_with(0x01020304u, rec);
	TEST_ASSERT_EQUAL_HEX8(0x04, rec[TFW_L0_FLOOR_O_VER]);
	TEST_ASSERT_EQUAL_HEX8(0x03, rec[TFW_L0_FLOOR_O_VER + 1]);
	TEST_ASSERT_EQUAL_HEX8(0x02, rec[TFW_L0_FLOOR_O_VER + 2]);
	TEST_ASSERT_EQUAL_HEX8(0x01, rec[TFW_L0_FLOOR_O_VER + 3]);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_HEX32(0x01020304u, floor);
}

static void test_an_erased_record_is_not_provisioned(void)
{
	uint8_t rec[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;

	erased(rec);
	TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);
}

/*
 * Only a record whose every byte is 0xFF (the flash erase state) is erased.
 * A damaged magic byte, a stray written byte or another record (a confirm
 * request) is damaged, not a fresh device, and is refused.
 */
static void test_a_damaged_magic_is_not_erased(void)
{
	uint8_t rec[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;
	uint16_t crc;

	rec_with(7, rec);
	rec[0] ^= 0x01;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);

	erased(rec);
	rec[TFW_L0_FLOOR_O_VER + 1] = 0x00;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);

	/* A confirm request's magic with a CRC that matches it is not a floor. */
	rec_with(7, rec);
	rec[0] = 0xC9;
	crc = tfw_crc16(rec, TFW_L0_FLOOR_O_CRC);
	rec[TFW_L0_FLOOR_O_CRC] = (uint8_t)crc;
	rec[TFW_L0_FLOOR_O_CRC + 1] = (uint8_t)(crc >> 8);
	TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);
}

static void test_a_torn_record_is_refused(void)
{
	uint8_t rec[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;

	rec_with(7, rec);
	rec[TFW_L0_FLOOR_O_CRC] ^= 0x01;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);

	rec_with(7, rec);
	rec[TFW_L0_FLOOR_O_VER] ^= 0x01;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);
}

static void test_the_floor_is_the_higher_valid_copy(void)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN];
	uint32_t floor;

	rec_with(5, a);
	rec_with(6, b);
	floor = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(6, floor);

	rec_with(6, a);
	rec_with(5, b);
	floor = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(6, floor);

	rec_with(6, a);
	rec_with(9, b);
	b[TFW_L0_FLOOR_O_CRC + 1] ^= 0x80;
	floor = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(6, floor);

	erased(a);
	rec_with(4, b);
	floor = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(4, floor);
}

static void test_no_valid_copy_is_floor_zero_and_not_provisioned(void)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;

	erased(a);
	erased(b);
	TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(0, floor);
}

/*
 * A torn copy carries the magic: a floor was written. With no valid copy left
 * the floor is lost, not absent, so the load fails closed and never reads it
 * as a fresh device's floor 0 (which would let any older image boot).
 */
static void test_torn_copies_with_no_valid_one_fail_closed(void)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;

	rec_with(5, a);
	a[TFW_L0_FLOOR_O_CRC] ^= 0x01;
	rec_with(6, b);
	b[TFW_L0_FLOOR_O_VER] ^= 0x01;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_CRC, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);

	/* One erased, one torn: a cut first write, floor 0 (#1388). */
	erased(a);
	TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(0, floor);
	floor = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_l0_floor_load(b, a, &floor));
	TEST_ASSERT_EQUAL_UINT32(0, floor);
}

/*
 * A copy with a damaged magic byte was written once: beside an erased copy,
 * or beside another damaged one, the floor is lost and the load fails closed
 * rather than reading floor 0. A valid copy beside it still gives its floor.
 */
static void test_a_damaged_magic_with_no_valid_copy_fails_closed(void)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;

	rec_with(7, a);
	a[0] ^= 0x01;
	erased(b);
	/* Beside an erased copy it is a cut first write: floor 0. */
	TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(0, floor);
	floor = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_l0_floor_load(b, a, &floor));
	TEST_ASSERT_EQUAL_UINT32(0, floor);
	floor = SENTINEL;

	rec_with(6, b);
	b[0] ^= 0x80;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_CRC, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, floor);

	rec_with(5, b);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_UINT32(5, floor);
}

static void test_an_equal_version_is_accepted(void)
{
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_check(5, 5));
}

static void test_a_higher_version_is_accepted(void)
{
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_check(6, 5));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_check(0xFFFFFFFFu, 5));
}

static void test_a_lower_version_is_refused(void)
{
	uint8_t a[TFW_L0_FLOOR_LEN], b[TFW_L0_FLOOR_LEN];
	uint32_t floor = SENTINEL;

	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_floor_check(4, 5));
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_floor_check(0, 1));

	rec_with(5, a);
	erased(b);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_load(a, b, &floor));
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_floor_check(4, floor));
}

static void test_an_unconfirmed_trial_leaves_the_floor(void)
{
	uint32_t next = SENTINEL;

	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_settle(0, 6, 5, &next));
	TEST_ASSERT_EQUAL_UINT32(5, next);
}

static void test_a_confirmed_trial_raises_the_floor_to_its_version(void)
{
	uint8_t rec[TFW_L0_FLOOR_LEN];
	uint32_t next = SENTINEL;
	uint32_t floor = SENTINEL;

	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_settle(1, 6, 5, &next));
	TEST_ASSERT_EQUAL_UINT32(6, next);

	/* The raised floor written and read back refuses the old image. */
	rec_with(next, rec);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_parse(rec, &floor));
	TEST_ASSERT_EQUAL_UINT32(6, floor);
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_floor_check(5, floor));
}

static void test_a_confirmed_version_at_or_below_the_floor_leaves_it(void)
{
	uint32_t next = SENTINEL;

	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_settle(1, 5, 5, &next));
	TEST_ASSERT_EQUAL_UINT32(5, next);
	next = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_settle(1, 4, 5, &next));
	TEST_ASSERT_EQUAL_UINT32(5, next);
}

static void test_a_step_past_the_limit_is_refused(void)
{
	uint32_t next = SENTINEL;

	TEST_ASSERT_EQUAL_INT(TFW_OK,
	                      tfw_l0_floor_settle(1, 5 + TFW_BOOT_FLOOR_MAX_STEP, 5, &next));
	TEST_ASSERT_EQUAL_UINT32(21, next);
	next = SENTINEL;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_l0_floor_settle(1, 22, 5, &next));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, next);
}

/* The secure version ESP-IDF burns into the eFuse never passes the version the
 * signed trailer names; below it is the usual case, a release that closes no
 * security hole. */
static void test_a_secure_version_above_the_image_version_is_refused(void)
{
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_secure_version_check(6, 5));
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION,
	                      tfw_l0_secure_version_check(0xFFFFFFFFu, 5));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_secure_version_check(5, 5));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_secure_version_check(1, 5));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_secure_version_check(1, 0xFFFFFFFFu));
}

#if !TFW_L0_FUSE_FLOOR
/*
 * This build defines no tfw_l0_fuse_floor_read, so any fuse reference in the
 * flag-off code would fail the link: the binary building is the proof that the
 * default build has no fuse path.
 */
static void test_the_flag_off_build_has_no_fuse_path(void)
{
	TEST_ASSERT_EQUAL_UINT32(0, TFW_L0_FUSE_FLOOR);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_secure_version_check(0, 5));
}
#else
static void test_the_fuse_floor_is_held_with_the_soft_floor(void)
{
	fuse_val = 3;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_secure_version_check(2, 5));
	TEST_ASSERT_EQUAL_UINT(1, fuse_reads);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_secure_version_check(3, 5));
	TEST_ASSERT_EQUAL_UINT(2, fuse_reads);
}

static void test_a_failed_fuse_read_fails_closed(void)
{
	fuse_st = TFW_ERR_INTERNAL;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_INTERNAL, tfw_l0_secure_version_check(5, 5));
	TEST_ASSERT_EQUAL_UINT(1, fuse_reads);
}
#endif

/* The tfw_floor partition, through the HAL mock: copy `copy` holds `floor`. */
static void put(uint8_t copy, uint32_t floor)
{
	tfw_l0_floor_record(floor, tfw_boot_mock_floor_copy(copy));
}

/* Copy `copy`'s floor, or SENTINEL when it does not parse. */
static uint32_t stored(uint8_t copy)
{
	uint32_t f = SENTINEL;

	(void)tfw_l0_floor_parse(tfw_boot_mock_floor_copy(copy), &f);
	return f;
}

static uint32_t floor_now(void)
{
	uint32_t f = SENTINEL;

	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_now(&f));
	return f;
}

static void test_the_floor_now_is_the_higher_stored_copy(void)
{
	put(0, 3);
	put(1, 7);
	TEST_ASSERT_EQUAL_UINT32(7, floor_now());
	put(0, 9);
	TEST_ASSERT_EQUAL_UINT32(9, floor_now());
}

static void test_an_erased_partition_is_floor_zero(void)
{
	TEST_ASSERT_EQUAL_UINT32(0, floor_now());
}

static void test_a_damaged_partition_refuses_every_version(void)
{
	uint32_t f = SENTINEL;

	put(0, 4);
	put(1, 4);
	tfw_boot_mock_floor_copy(0)[0] = 0x00u;           /* a damaged magic */
	tfw_boot_mock_floor_copy(1)[TFW_L0_FLOOR_O_CRC] ^= 0x01u; /* torn */
	TEST_ASSERT_EQUAL_INT(TFW_ERR_CRC, tfw_l0_floor_now(&f));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, f);
}

static void test_a_missing_partition_is_not_floor_zero(void)
{
	uint32_t f = SENTINEL;

	tfw_boot_mock_floor_absent(1);
	TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_l0_floor_now(&f));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, f);
	TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_l0_floor_commit(1, 3));
}

static void test_a_confirmed_commit_raises_the_floor(void)
{
	put(0, 2);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 4));
	TEST_ASSERT_EQUAL_UINT32(4, floor_now());
}

static void test_a_confirmed_commit_writes_the_stale_copy_only(void)
{
	put(0, 5);
	put(1, 2);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 6));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(0));
	TEST_ASSERT_EQUAL_UINT(1, tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(5, stored(0));
	TEST_ASSERT_EQUAL_UINT32(6, stored(1));
}

static void test_a_second_commit_alternates_the_copy(void)
{
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 1));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 2));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 3));
	/* The first raise wrote both copies; each later one the lower copy. */
	TEST_ASSERT_EQUAL_UINT(2, tfw_boot_mock_floor_writes(0));
	TEST_ASSERT_EQUAL_UINT(2, tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(3, stored(0));
	TEST_ASSERT_EQUAL_UINT32(2, stored(1));
	TEST_ASSERT_EQUAL_UINT32(3, floor_now());
}

/*
 * #1406 finding 1: the first raise writes A, reads it back, then B. A copy
 * that rots after the only raise so far finds the floor in the other copy,
 * never floor 0; both rotted is refused.
 */
static void test_a_first_raise_writes_both_copies_and_survives_a_rotted_one(void)
{
	uint32_t f = SENTINEL;

	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 4));
	TEST_ASSERT_EQUAL_UINT(1, tfw_boot_mock_floor_writes(0));
	TEST_ASSERT_EQUAL_UINT(1, tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(4, stored(0));
	TEST_ASSERT_EQUAL_UINT32(4, stored(1));

	tfw_boot_mock_floor_copy(0)[TFW_L0_FLOOR_O_CRC] ^= 0x01u;
	TEST_ASSERT_EQUAL_UINT32(4, floor_now());
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_floor_check(3, floor_now()));

	tfw_boot_mock_floor_copy(1)[TFW_L0_FLOOR_O_VER] ^= 0x01u;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_CRC, tfw_l0_floor_now(&f));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, f);
}

/*
 * A cut between the first raise's two writes (or a one-copy record #1388
 * left) is A valid, B erased: the next confirmed settle writes B, so A
 * rotting later is not floor 0.
 */
static void test_a_confirm_writes_the_missing_copy(void)
{
	put(0, 4);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 4));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(0));
	TEST_ASSERT_EQUAL_UINT(1, tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(4, stored(1));
	tfw_boot_mock_floor_copy(0)[TFW_L0_FLOOR_O_CRC] ^= 0x01u;
	TEST_ASSERT_EQUAL_UINT32(4, floor_now());
}

/* #1406 finding 2: one failed read-back read is retried and the commit holds. */
static void test_a_failed_read_back_is_read_again(void)
{
	put(0, 5);
	put(1, 5);
	tfw_boot_mock_floor_read_fail(1u);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 6));
	TEST_ASSERT_EQUAL_UINT32(6, floor_now());
}

/*
 * Two failed read-back reads: the write may have landed, so the commit is
 * TFW_L0_FLOOR_UNVERIFIED, not an error settle_trial would end the trial on;
 * the next settle finds the risen floor and confirms.
 */
static void test_a_read_back_failing_twice_is_unverified(void)
{
	put(0, 5);
	put(1, 5);
	tfw_boot_mock_floor_read_fail(2u);
	TEST_ASSERT_EQUAL_INT(TFW_L0_FLOOR_UNVERIFIED, tfw_l0_floor_commit(1, 6));
	TEST_ASSERT_NOT_EQUAL(TFW_OK, TFW_L0_FLOOR_UNVERIFIED);
	TEST_ASSERT_EQUAL_UINT32(6, floor_now());
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 6));
	TEST_ASSERT_EQUAL_UINT(1, tfw_boot_mock_floor_writes(0) + tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(6, floor_now());
}

static void test_an_unconfirmed_commit_writes_nothing(void)
{
	put(0, 3);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(0, 9));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(0));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(3, floor_now());
}

static void test_a_commit_at_or_below_the_floor_writes_nothing(void)
{
	put(0, 5);
	put(1, 5);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 5));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 4));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(0));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(5, floor_now());
}

static void test_a_commit_torn_mid_write_keeps_the_old_floor(void)
{
	put(0, 5);
	tfw_boot_mock_floor_tear(3u);
	TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_l0_floor_commit(1, 6));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(0));
	TEST_ASSERT_EQUAL_UINT32(5, stored(0));
	TEST_ASSERT_EQUAL_UINT32(5, floor_now());
}

/* #1388: a power cut in a fresh device's first raise must not brick it. */
static void test_a_first_commit_torn_on_a_fresh_device_is_floor_zero(void)
{
	/*
	 * #1388 review (medium): both copies erased, the first raise cut mid
	 * write leaves copy A damaged and B erased. The board must still read
	 * floor 0 and boot a slot, not refuse every slot until a serial erase.
	 */
	tfw_boot_mock_floor_tear(3u);
	TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_l0_floor_commit(1, 4));
	TEST_ASSERT_EQUAL_UINT(0, tfw_boot_mock_floor_writes(1));
	TEST_ASSERT_EQUAL_UINT32(0, floor_now());
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_check(1, floor_now()));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 4));
	TEST_ASSERT_EQUAL_UINT32(4, floor_now());
}

/* A cut on a later raise writes the lower copy: the higher one stays. */
static void test_a_later_commit_torn_keeps_the_higher_copy(void)
{
	put(0, 5);
	put(1, 6);
	tfw_boot_mock_floor_tear(3u);
	TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_l0_floor_commit(1, 7));
	TEST_ASSERT_EQUAL_UINT32(6, stored(1));
	TEST_ASSERT_EQUAL_UINT32(6, floor_now());
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_commit(1, 7));
	TEST_ASSERT_EQUAL_UINT32(7, floor_now());
}

/* Both copies damaged is no cut: a floor was lost, every commit refused. */
static void test_both_copies_damaged_refuse_a_commit(void)
{
	uint32_t f = SENTINEL;

	put(0, 4);
	put(1, 5);
	tfw_boot_mock_floor_copy(0)[TFW_L0_FLOOR_O_CRC] ^= 0x01u;
	tfw_boot_mock_floor_copy(1)[TFW_L0_FLOOR_O_CRC] ^= 0x01u;
	TEST_ASSERT_EQUAL_INT(TFW_ERR_CRC, tfw_l0_floor_now(&f));
	TEST_ASSERT_EQUAL_HEX32(SENTINEL, f);
	TEST_ASSERT_EQUAL_INT(TFW_ERR_CRC, tfw_l0_floor_commit(1, 6));
}

static void test_a_commit_that_reads_back_wrong_is_refused(void)
{
	put(0, 5);
	tfw_boot_mock_floor_flip(0x01u);
	TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_l0_floor_commit(1, 6));
	TEST_ASSERT_EQUAL_UINT32(5, stored(0));
	TEST_ASSERT_EQUAL_UINT32(5, floor_now());
}

#if TFW_L0_FUSE_FLOOR
/* The record holds image_version, the eFuse secure_version: neither floor
 * stands in for the other, whichever is the higher. */
static void test_each_floor_is_held_against_its_own_number(void)
{
	put(0, 7);
	fuse_val = 3;
	TEST_ASSERT_EQUAL_UINT32(7, floor_now());
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_floor_check(6, floor_now()));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_check(7, floor_now()));
	TEST_ASSERT_EQUAL_UINT(0, fuse_reads);
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_secure_version_check(3, 7));
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_secure_version_check(2, 7));

	put(0, 3);
	fuse_val = 5;
	TEST_ASSERT_EQUAL_UINT32(3, floor_now());
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_floor_check(4, floor_now()));
	TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_l0_secure_version_check(4, 6));
	TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_l0_secure_version_check(5, 6));
}
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_a_record_round_trips_its_floor);
	RUN_TEST(test_an_erased_record_is_not_provisioned);
	RUN_TEST(test_a_damaged_magic_is_not_erased);
	RUN_TEST(test_a_torn_record_is_refused);
	RUN_TEST(test_the_floor_is_the_higher_valid_copy);
	RUN_TEST(test_no_valid_copy_is_floor_zero_and_not_provisioned);
	RUN_TEST(test_torn_copies_with_no_valid_one_fail_closed);
	RUN_TEST(test_a_damaged_magic_with_no_valid_copy_fails_closed);
	RUN_TEST(test_an_equal_version_is_accepted);
	RUN_TEST(test_a_higher_version_is_accepted);
	RUN_TEST(test_a_lower_version_is_refused);
	RUN_TEST(test_an_unconfirmed_trial_leaves_the_floor);
	RUN_TEST(test_a_confirmed_trial_raises_the_floor_to_its_version);
	RUN_TEST(test_a_confirmed_version_at_or_below_the_floor_leaves_it);
	RUN_TEST(test_a_step_past_the_limit_is_refused);
	RUN_TEST(test_the_floor_now_is_the_higher_stored_copy);
	RUN_TEST(test_an_erased_partition_is_floor_zero);
	RUN_TEST(test_a_damaged_partition_refuses_every_version);
	RUN_TEST(test_a_missing_partition_is_not_floor_zero);
	RUN_TEST(test_a_confirmed_commit_raises_the_floor);
	RUN_TEST(test_a_confirmed_commit_writes_the_stale_copy_only);
	RUN_TEST(test_a_second_commit_alternates_the_copy);
	RUN_TEST(test_a_first_raise_writes_both_copies_and_survives_a_rotted_one);
	RUN_TEST(test_a_confirm_writes_the_missing_copy);
	RUN_TEST(test_a_failed_read_back_is_read_again);
	RUN_TEST(test_a_read_back_failing_twice_is_unverified);
	RUN_TEST(test_an_unconfirmed_commit_writes_nothing);
	RUN_TEST(test_a_commit_at_or_below_the_floor_writes_nothing);
	RUN_TEST(test_a_commit_torn_mid_write_keeps_the_old_floor);
	RUN_TEST(test_a_first_commit_torn_on_a_fresh_device_is_floor_zero);
	RUN_TEST(test_a_later_commit_torn_keeps_the_higher_copy);
	RUN_TEST(test_both_copies_damaged_refuse_a_commit);
	RUN_TEST(test_a_commit_that_reads_back_wrong_is_refused);
	RUN_TEST(test_a_secure_version_above_the_image_version_is_refused);
#if !TFW_L0_FUSE_FLOOR
	RUN_TEST(test_the_flag_off_build_has_no_fuse_path);
#else
	RUN_TEST(test_the_fuse_floor_is_held_with_the_soft_floor);
	RUN_TEST(test_a_failed_fuse_read_fails_closed);
	RUN_TEST(test_each_floor_is_held_against_its_own_number);
#endif
	return UNITY_END();
}
