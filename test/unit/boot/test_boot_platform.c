/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The platform-reserved EEPROM region.
 *
 * Every interesting case here is a corruption case, and none of them is
 * convenient to produce on a bench: a region that was never written, one whose
 * CRC no longer matches because the supply sagged mid-write, one from a layout
 * version this build does not know. test_boot_platform_mutate.c drives every
 * one of them, every byte at every value against a model of the parser; this
 * file keeps the round trip and the literal layout.
 */

#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "boot_platform.h"

void setUp(void) {}
void tearDown(void) {}

static void build(uint8_t raw[TFW_BOOT_EE_BLOCK_LEN], tfw_boot_platform_t *p)
{
    memset(raw, 0xFF, TFW_BOOT_EE_BLOCK_LEN);
    memset(p, 0, sizeof *p);
    memset(p->pubkey_hash, 0x11, sizeof p->pubkey_hash);
    memset(p->serial, 0x22, sizeof p->serial);
    memset(p->operator_pubkey, 0x33, sizeof p->operator_pubkey);
    p->rollback_floor = 4u;
    p->boot_count     = 17u;
    p->boot_state     = TFW_BOOT_STATE_GOOD;
    p->ota_state      = TFW_BOOT_OTA_IDLE;
    p->fail_count     = 2u;
    tfw_boot_platform_serialise(p, raw);
}

static void test_round_trips_every_field(void)
{
    uint8_t raw[TFW_BOOT_EE_BLOCK_LEN];
    tfw_boot_platform_t in, out;

    build(raw, &in);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_boot_platform_parse(raw, &out));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.pubkey_hash, out.pubkey_hash, TFW_BOOT_MEASURE_LEN);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.serial, out.serial, TFW_BOOT_SERIAL_LEN);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.operator_pubkey, out.operator_pubkey,
                                   TFW_BOOT_OPERATOR_PUBKEY_LEN);
    TEST_ASSERT_EQUAL_UINT32(in.rollback_floor, out.rollback_floor);
    TEST_ASSERT_EQUAL_UINT32(in.boot_count, out.boot_count);
    TEST_ASSERT_EQUAL_UINT8(in.boot_state, out.boot_state);
    TEST_ASSERT_EQUAL_UINT16(in.fail_count, out.fail_count);
}

/* The block is copied whole, so the multi-byte fields are only as right as the
 * target's byte order. These literals are the layout: little-endian, each field
 * at its offset. They are not computed from the code they check. */
static void test_multi_byte_fields_are_little_endian_at_their_offsets(void)
{
    static const uint8_t floor[4] = { 0x04u, 0x03u, 0x02u, 0x01u };
    static const uint8_t count[4] = { 0x0Du, 0x0Cu, 0x0Bu, 0x0Au };
    static const uint8_t fails[2] = { 0x06u, 0x05u };
    uint8_t raw[TFW_BOOT_EE_BLOCK_LEN];
    tfw_boot_platform_t p;

    build(raw, &p);
    p.rollback_floor = 0x01020304u;
    p.boot_count     = 0x0A0B0C0Du;
    p.fail_count     = 0x0506u;
    tfw_boot_platform_serialise(&p, raw);

    TEST_ASSERT_EQUAL_HEX8_ARRAY(floor, &raw[40], 4);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(count, &raw[44], 4);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(fails, &raw[50], 2);

    memset(&p, 0, sizeof p);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_boot_platform_parse(raw, &p));
    TEST_ASSERT_EQUAL_HEX32(0x01020304u, p.rollback_floor);
    TEST_ASSERT_EQUAL_HEX32(0x0A0B0C0Du, p.boot_count);
    TEST_ASSERT_EQUAL_HEX16(0x0506u, p.fail_count);
}

static void test_the_crc_covers_everything_below_it(void)
{
    uint8_t raw[TFW_BOOT_EE_BLOCK_LEN];
    tfw_boot_platform_t p;
    uint16_t before;
    uint16_t i;

    build(raw, &p);
    before = tfw_boot_platform_crc(raw);
    for (i = 0u; i < TFW_BOOT_EE_O_CRC; i++) {      /* every byte below the CRC */
        raw[i] ^= 0xFFu;
        TEST_ASSERT_NOT_EQUAL(before, tfw_boot_platform_crc(raw));
        raw[i] ^= 0xFFu;
    }
    for (i = TFW_BOOT_EE_O_CRC; i < TFW_BOOT_EE_BLOCK_LEN; i++) {   /* and not itself */
        raw[i] ^= 0xFFu;
        TEST_ASSERT_EQUAL_HEX16(before, tfw_boot_platform_crc(raw));
        raw[i] ^= 0xFFu;
    }
}

/*
 * A LITERAL, exactly as testdata/vectors.h's are -- the 192 bytes
 * `tfwprov --bake-eeprom --serial 000102030405060708090a0b0c0d0e0f --out
 * test.eep` actually wrote, decoded from its own Intel HEX output. This is
 * the cross-implementation check issue #6 asks for: sdk/go's
 * BuildPlatformBlock and this file's tfw_boot_platform_parse are two
 * implementations of one layout, and the only way to know they agree is to
 * run one's OUTPUT through the other's PARSER. A change to either side that
 * broke agreement would pass every test that only exercises one of them.
 *
 * Regenerated for layout_version 2 when issue #4 added operator_pubkey and
 * grew the block from 128 to 192 bytes -- the old 128-byte v1 vector is
 * gone rather than kept alongside this one, because it pinned a layout this
 * parser no longer accepts at all (TFW_ERR_UNSUPPORTED), not a value it could
 * still decode differently; there is nothing left for it to check.
 */
static void test_a_baked_eeprom_image_is_decoded_correctly(void)
{
    static const uint8_t raw[TFW_BOOT_EE_BLOCK_LEN] = {
        0x54u,0x46u,0x50u,0x52u,0x02u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,
        0x08u,0x09u,0x0Au,0x0Bu,0x0Cu,0x0Du,0x0Eu,0x0Fu,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,
        0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0x00u,0xD5u,0xADu
    };
    static const uint8_t want_serial[TFW_BOOT_SERIAL_LEN] = {
        0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,
        0x08u,0x09u,0x0Au,0x0Bu,0x0Cu,0x0Du,0x0Eu,0x0Fu
    };
    tfw_boot_platform_t p;

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_boot_platform_parse(raw, &p));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_serial, p.serial, TFW_BOOT_SERIAL_LEN);
    /* A factory-fresh bake: nothing has booted yet. */
    TEST_ASSERT_EQUAL_UINT32(0u, p.rollback_floor);
    TEST_ASSERT_EQUAL_UINT32(0u, p.boot_count);
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_STATE_EMPTY, p.boot_state);
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_IDLE, p.ota_state);
}


/*
 * The platform block the release v0.5.2-alpha wrote, recorded by
 * sdk/go/eeprom_golden_test.go from BuildPlatformBlock with invented values:
 * a counting serial, the SHA-256 of an Ed25519 key made for the test, and a
 * P-256 operator key made for the test. A device keeps this block across
 * every update, so the current parser must read it to the same values. A new
 * layout takes a new TFW_BOOT_EE_VERSION and a new file; this one is never
 * rewritten.
 */
#define PLATFORM_GOLDEN "v0.5.2-alpha-platform-block.bin"

static void test_the_recorded_v0_5_2_platform_block_is_decoded(void)
{
    static const uint8_t want_hash[TFW_BOOT_MEASURE_LEN] = {
        0xFCu,0x5Eu,0x61u,0x18u,0xDCu,0x84u,0x04u,0xAFu,0xC5u,0xCFu,0xA8u,0x96u,
        0xFCu,0x9Bu,0x4Au,0x42u,0x6Du,0x2Cu,0x4Cu,0x5Au,0xD8u,0x28u,0xCDu,0x7Du,
        0x31u,0x2Fu,0xCDu,0xDAu,0x20u,0x7Eu,0x66u,0xB3u
    };
    static const uint8_t want_serial[TFW_BOOT_SERIAL_LEN] = {
        0x40u,0x41u,0x42u,0x43u,0x44u,0x45u,0x46u,0x47u,
        0x48u,0x49u,0x4Au,0x4Bu,0x4Cu,0x4Du,0x4Eu,0x4Fu
    };
    static const uint8_t want_op[TFW_BOOT_OPERATOR_PUBKEY_LEN] = {
        0x23u,0x93u,0x33u,0xCBu,0xDBu,0x9Bu,0xACu,0x00u,0x40u,0x2Cu,0x89u,0x3Cu,
        0xCCu,0x22u,0xBBu,0xAFu,0x0Fu,0x45u,0x39u,0xC2u,0xF2u,0xB7u,0xB2u,0x56u,
        0x61u,0xEAu,0xB4u,0xBAu,0x26u,0xE8u,0xFEu,0x4Eu,0x80u,0xD6u,0xDDu,0x2Cu,
        0x53u,0x74u,0x8Au,0x3Fu,0x82u,0x3Cu,0x73u,0x9Eu,0x7Fu,0x94u,0xC8u,0xB9u,
        0x81u,0xD6u,0xECu,0x8Bu,0x94u,0xFAu,0x5Eu,0x8Du,0x92u,0xBAu,0x84u,0x1Bu,
        0xCEu,0x10u,0xBCu,0x78u
    };
    const char *path = EEPROM_GOLDEN_DIR "/" PLATFORM_GOLDEN;
    uint8_t     raw[TFW_BOOT_EE_BLOCK_LEN + 1u];
    tfw_boot_platform_t p;
    size_t      n;
    FILE       *f;

    f = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(f, path);
    n = fread(raw, 1u, sizeof raw, f);
    fclose(f);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TFW_BOOT_EE_BLOCK_LEN, n, path);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(2u, raw[TFW_BOOT_EE_O_LAYOUT], path);

    memset(&p, 0xA5, sizeof p);
    TEST_ASSERT_EQUAL_INT_MESSAGE(TFW_OK, tfw_boot_platform_parse(raw, &p), path);
    TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE(want_hash, p.pubkey_hash, TFW_BOOT_MEASURE_LEN, path);
    TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE(want_serial, p.serial, TFW_BOOT_SERIAL_LEN, path);
    TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE(want_op, p.operator_pubkey,
                                          TFW_BOOT_OPERATOR_PUBKEY_LEN, path);
    /* A factory-fresh block: nothing has booted yet. */
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, p.rollback_floor, path);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, p.boot_count, path);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(TFW_BOOT_STATE_EMPTY, p.boot_state, path);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(TFW_BOOT_OTA_IDLE, p.ota_state, path);
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(0u, p.fail_count, path);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_round_trips_every_field);
    RUN_TEST(test_multi_byte_fields_are_little_endian_at_their_offsets);
    RUN_TEST(test_the_crc_covers_everything_below_it);
    RUN_TEST(test_a_baked_eeprom_image_is_decoded_correctly);
    RUN_TEST(test_the_recorded_v0_5_2_platform_block_is_decoded);
    return UNITY_END();
}
