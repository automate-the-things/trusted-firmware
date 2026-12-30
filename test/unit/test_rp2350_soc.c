/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The RP2350 port's arithmetic and encodings (src/hal/cortex-m/rp2350/
 * soc_calc.h), checked on x86: everything in the SoC files that is not a
 * register access.
 *
 * The IMAGE_DEF words are literals on purpose, as the wire vectors are: they
 * are the minimal secure Arm executable block for an RP2350 as [RP-DS]'s boot
 * ROM chapter lays it out, and a change to the macros that build them must
 * fail here rather than leave the boot ROM refusing the image on the bench.
 */

#include "unity.h"
#include "../../src/hal/cortex-m/rp2350/soc_calc.h"

void setUp(void) {}
void tearDown(void) {}

static void test_image_def_is_the_minimal_secure_arm_exe_block(void)
{
    static const uint32_t want[5] = {
        0xFFFFDED3u,    /* PICOBIN_BLOCK_MARKER_START */
        0x10210142u,    /* IMAGE_TYPE, 1 word: EXE, Secure, Arm, RP2350 */
        0x000001FFu,    /* LAST, 1 word of items before it */
        0x00000000u,    /* the link: a loop of one block */
        0xAB123579u,    /* PICOBIN_BLOCK_MARKER_END */
    };
    static const uint32_t got[TFW_RP_IMAGE_DEF_WORDS] = TFW_RP_IMAGE_DEF_INIT;

    TEST_ASSERT_EQUAL_UINT32(5u, TFW_RP_IMAGE_DEF_WORDS);
    TEST_ASSERT_EQUAL_HEX32_ARRAY(want, got, 5u);
}

/*
 * The signed block's vector. The image is 32 KiB at the start of flash and the
 * block follows a vector table of 68 words, so it starts at 0x10000110.
 *
 * The values are published ones: RFC 6979 appendix A.2.5, the P-256 public key
 * (Ux, then Uy) and its signature (r, then s) with SHA-256 over the message
 * "sample", and that message's SHA-256. They fill the fields and no more: the
 * boot ROM takes secp256k1, on which this key is not a point, so the ROM would
 * refuse this block, and the hash is not the image's. Each word is four bytes
 * of the RFC's value, first byte lowest. [RP-DS] orders the words (tables 490
 * and 491) and names no byte order for a key, so the layout takes words.
 */
#define VEC_START 0x10000000u
#define VEC_BLOCK 0x10000110u
#define VEC_END   0x10008000u

static const uint32_t vec_hash[8] = {
    0xE1DB2BAFu, 0xC16E9BAAu, 0xD6E1ADE2u, 0xC71FF494u,
    0x021D831Au, 0x1589E968u, 0x8A3D1162u, 0xBFD1AD62u,
};
static const uint32_t vec_key[16] = {
    0xBAD4FE60u, 0x319D5A25u, 0x74EB61C9u, 0x686D35C6u,
    0x92B849C0u, 0x6CFA613Bu, 0x2E6269E6u, 0xB69FF260u,
    0x10FE0379u, 0x99BCB808u, 0xE9E91AA4u, 0x64BC2856u,
    0x0CB2F1F2u, 0x519F7E2Du, 0x94C2A377u, 0x992246D4u,
};
static const uint32_t vec_sig[16] = {
    0x2A8BD4EFu, 0xFDA8B6ACu, 0x9CDD4011u, 0xD6815ED4u,
    0x7B872C9Du, 0x91F9AA56u, 0xA80E4DC3u, 0x1637AF4Eu,
    0x941CCBF7u, 0x417C652Du, 0xA1C736D4u, 0x659FE2B6u,
    0xDB00E9F3u, 0x06F4AFB9u, 0x2FABC44Du, 0xA8CD3A84u,
};

static uint8_t signed_block(uint32_t *w, uint32_t start, uint32_t end, uint32_t block)
{
    return tfw_rp_image_def_signed(w, start, end, block, vec_hash, vec_key, vec_sig);
}

static void test_signed_image_def_equals_its_vector(void)
{
    static const uint32_t want[56] = {
        0xFFFFDED3u,    /* PICOBIN_BLOCK_MARKER_START, table 487 */
        0x10210142u,    /* IMAGE_TYPE, 1 word: EXE, Secure, Arm, RP2350, table 492 */
        0x02000706u,    /* LOAD_MAP, 7 words: relative, 2 entries, table 494 */
        0xFFFFFEE8u,    /*   the image's start, 0x118 before this item */
        0x10000000u,    /*   runs where it is stored */
        0x00000110u,    /*   up to the block */
        0x000000D8u,    /*   the block's end, 0xD8 after this item */
        0x100001F0u,    /*   runs where it is stored */
        0x00007E10u,    /*   up to the image's end */
        0x01000247u,    /* HASH_DEF, 2 words: SHA-256, table 489 */
        0x0000000Cu,    /*   12 words of this block are hashed */
        0x01002109u,    /* SIGNATURE, 33 words: secp256k1, table 491 */
        0xBAD4FE60u, 0x319D5A25u, 0x74EB61C9u, 0x686D35C6u,    /* public key */
        0x92B849C0u, 0x6CFA613Bu, 0x2E6269E6u, 0xB69FF260u,
        0x10FE0379u, 0x99BCB808u, 0xE9E91AA4u, 0x64BC2856u,
        0x0CB2F1F2u, 0x519F7E2Du, 0x94C2A377u, 0x992246D4u,
        0x2A8BD4EFu, 0xFDA8B6ACu, 0x9CDD4011u, 0xD6815ED4u,    /* signature */
        0x7B872C9Du, 0x91F9AA56u, 0xA80E4DC3u, 0x1637AF4Eu,
        0x941CCBF7u, 0x417C652Du, 0xA1C736D4u, 0x659FE2B6u,
        0xDB00E9F3u, 0x06F4AFB9u, 0x2FABC44Du, 0xA8CD3A84u,
        0x0000094Bu,    /* HASH_VALUE, 9 words, table 490 */
        0xE1DB2BAFu, 0xC16E9BAAu, 0xD6E1ADE2u, 0xC71FF494u,
        0x021D831Au, 0x1589E968u, 0x8A3D1162u, 0xBFD1AD62u,
        0x000034FFu,    /* LAST, 52 words of items before it, table 487 */
        0x00000000u,    /* the link: a loop of one block */
        0xAB123579u,    /* PICOBIN_BLOCK_MARKER_END */
    };
    uint32_t got[TFW_RP_IMAGE_DEF_SIGNED_WORDS] = { 0u };

    TEST_ASSERT_EQUAL_UINT32(56u, TFW_RP_IMAGE_DEF_SIGNED_WORDS);
    TEST_ASSERT_EQUAL_UINT8(1u, signed_block(got, VEC_START, VEC_END, VEC_BLOCK));
    TEST_ASSERT_EQUAL_HEX32_ARRAY(want, got, 56u);
}

/*
 * Reads the block back as the boot ROM does: a relative entry's storage address
 * counts from the LOAD_MAP item ([RP-DS] table 494), and the block's own hashed
 * words count from its header (table 489).
 */
static void test_the_load_map_covers_the_image_and_the_block_up_to_the_signature(void)
{
    uint32_t w[TFW_RP_IMAGE_DEF_SIGNED_WORDS] = { 0u };
    uint32_t next = VEC_START;
    uint32_t hashed;
    uint32_t map = 1u;
    uint32_t def;
    uint32_t i;

    TEST_ASSERT_EQUAL_UINT8(1u, signed_block(w, VEC_START, VEC_END, VEC_BLOCK));
    map += (w[map] >> 8) & 0xFFu;                   /* past IMAGE_TYPE */
    TEST_ASSERT_EQUAL_HEX32(0x06u, w[map] & 0xFFu);
    TEST_ASSERT_EQUAL_HEX32(0x02u, w[map] >> 24);   /* relative, two entries */

    for (i = 0u; i < 2u; i++) {
        const uint32_t *entry = &w[map + 1u + 3u * i];

        TEST_ASSERT_EQUAL_HEX32(next, entry[1]);
        TEST_ASSERT_EQUAL_HEX32(entry[1], VEC_BLOCK + 4u * map + entry[0]);
        next = entry[1] + entry[2];
        if (i == 0u) {
            TEST_ASSERT_EQUAL_HEX32(VEC_BLOCK, next);
            next += (uint32_t)sizeof w;
        }
    }
    TEST_ASSERT_EQUAL_HEX32(VEC_END, next);

    /* The hashed words end with the SIGNATURE item's first word (§5.10.2). */
    def = map + ((w[map] >> 8) & 0xFFFFu);
    TEST_ASSERT_EQUAL_HEX32(0x47u, w[def] & 0xFFu);
    hashed = w[def + 1u];
    TEST_ASSERT_EQUAL_UINT32(def + 3u, hashed);
    TEST_ASSERT_EQUAL_HEX32(0x09u, w[hashed - 1u] & 0xFFu);
    TEST_ASSERT_EQUAL_HEX32(vec_key[0], w[hashed]);

    /* The boot ROM ignores an IMAGE_DEF over 384 bytes (§5.9.1). */
    TEST_ASSERT_TRUE(sizeof w <= 384u);
}

static void test_signed_image_def_refuses_a_block_outside_its_image(void)
{
    uint32_t w[TFW_RP_IMAGE_DEF_SIGNED_WORDS] = { 0u };
    uint32_t last = VEC_END - (uint32_t)sizeof w;

    /* A load map takes word-aligned addresses only (§5.9.3.2, RP2350-E25). */
    TEST_ASSERT_EQUAL_UINT8(0u, signed_block(w, VEC_START + 2u, VEC_END, VEC_BLOCK));
    TEST_ASSERT_EQUAL_UINT8(0u, signed_block(w, VEC_START, VEC_END + 2u, VEC_BLOCK));
    TEST_ASSERT_EQUAL_UINT8(0u, signed_block(w, VEC_START, VEC_END, VEC_BLOCK + 2u));
    /* The vector table comes before the block, and code after it. */
    TEST_ASSERT_EQUAL_UINT8(0u, signed_block(w, VEC_START, VEC_END, VEC_START));
    TEST_ASSERT_EQUAL_UINT8(0u, signed_block(w, VEC_START, VEC_END, last));
    TEST_ASSERT_EQUAL_UINT8(0u, signed_block(w, VEC_START, VEC_END, VEC_END + 4u));
    TEST_ASSERT_EQUAL_HEX32(0u, w[0]);
    TEST_ASSERT_EQUAL_UINT8(1u, signed_block(w, VEC_START, VEC_END, last - 4u));
}

static void test_xosc_startup_delay_for_the_12mhz_crystal(void)
{
    /* ((12000 + 128) / 256) * 64 = 47 * 64 */
    TEST_ASSERT_EQUAL_UINT32(3008u, tfw_rp_xosc_startup(12000000u));
    TEST_ASSERT_TRUE(tfw_rp_xosc_startup(12000000u) <= TFW_RP_XOSC_DELAY_MAX);
}

static void test_uart_divisors_at_115200_from_12mhz(void)
{
    uint32_t ibrd = 0u;
    uint32_t fbrd = 0u;

    /* 4 * 12e6 / 115200 = 416.67, rounded 417 = 6 * 64 + 33 */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_uart_divisors(12000000u, 115200u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(6u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(33u, fbrd);
}

static void test_uart_divisors_at_9600_from_12mhz(void)
{
    uint32_t ibrd = 0u;
    uint32_t fbrd = 0u;

    /* 4 * 12e6 / 9600 = 5000 = 78 * 64 + 8 */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_uart_divisors(12000000u, 9600u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(78u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(8u, fbrd);
}

static void test_uart_divisors_match_the_datasheet_worked_example(void)
{
    uint32_t ibrd = 0u;
    uint32_t fbrd = 0u;

    /* [RP-DS] §12.1.7.1: 125 MHz at 115200 baud gives BRDI 67, m 52. */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_uart_divisors(125000000u, 115200u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(67u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(52u, fbrd);
}

static void test_uart_divisors_refuse_what_the_part_cannot_make(void)
{
    uint32_t ibrd = 0xA5u;
    uint32_t fbrd = 0x5Au;

    /* No rate at all. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_uart_divisors(12000000u, 0u, &ibrd, &fbrd));
    /* Faster than clk / 16: the integer divisor would be 0. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_uart_divisors(12000000u, 1000000u, &ibrd, &fbrd));
    /* Slower than clk / (16 * 65535): the integer divisor would not fit. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_uart_divisors(12000000u, 11u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(0xA5u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(0x5Au, fbrd);
}

static void test_uart_divisors_at_the_edges_of_the_integer_range(void)
{
    uint32_t ibrd = 0u;
    uint32_t fbrd = 0u;

    /* clk / 16 exactly: divisor 1.0 */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_uart_divisors(12000000u, 750000u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(1u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(0u, fbrd);
    /* 4 * 12e6 / 12 = 4000000 = 62500 * 64 */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_uart_divisors(12000000u, 12u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(62500u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(0u, fbrd);
}

static void test_uart_divisors_refuse_a_fraction_on_the_largest_integer(void)
{
    uint32_t ibrd = 0xA5u;
    uint32_t fbrd = 0x5Au;

    /* 4 * 1048563 = 4194252 = 65535 * 64 + 12: at IBRD 65535 the fraction
     * must be 0 ([RP-DS] §12.1.7.1), so refused, both left as they were */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_uart_divisors(1048563u, 1u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(0xA5u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(0x5Au, fbrd);
    /* 4 * 1048560 = 4194240 = 65535 * 64: the largest divisor, kept */
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_uart_divisors(1048560u, 1u, &ibrd, &fbrd));
    TEST_ASSERT_EQUAL_UINT32(65535u, ibrd);
    TEST_ASSERT_EQUAL_UINT32(0u, fbrd);
}

static void test_pad_value_input_and_output(void)
{
    /* IE, 4 mA drive, Schmitt; ISO, OD, PUE and PDE clear */
    TEST_ASSERT_EQUAL_HEX32(0x52u, tfw_rp_pad_value(0u));
}

static void test_pad_value_input_pullup(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x5Au, tfw_rp_pad_value(1u));
}

/* ---- I2C SCL counts ([RP-DS] §12.2.14.1, figure 94; §12.2.14.2.1) */

static void test_i2c_timing_fast_mode_at_12mhz(void)
{
    tfw_rp_i2c_timing_t t;

    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_i2c_timing(12000000u, 400000u, &t));
    TEST_ASSERT_EQUAL_UINT32(1u, t.spklen);
    TEST_ASSERT_EQUAL_UINT32(17u, t.lcnt);
    TEST_ASSERT_EQUAL_UINT32(7u, t.hcnt);
    /* low = LCNT+1 = 18 cycles = 1500 ns >= 1300 ns; high = HCNT+SPKLEN+7 =
     * 15 cycles = 1250 ns >= 600 ns; period 33 cycles, never faster. */
    TEST_ASSERT_EQUAL_UINT32(33u, (t.lcnt + 1u) + (t.hcnt + t.spklen + 7u));
}

static void test_i2c_timing_standard_mode_at_12mhz(void)
{
    tfw_rp_i2c_timing_t t;

    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_i2c_timing(12000000u, 100000u, &t));
    TEST_ASSERT_EQUAL_UINT32(1u, t.spklen);
    TEST_ASSERT_EQUAL_UINT32(71u, t.lcnt);
    TEST_ASSERT_EQUAL_UINT32(40u, t.hcnt);
    TEST_ASSERT_EQUAL_UINT32(120u, (t.lcnt + 1u) + (t.hcnt + t.spklen + 7u));
}

/* At 12.1 MHz the 3/5 split leaves a 48-cycle high, 3.97 us: below
 * standard mode's 4.0 us tHIGH (and tHD;STA, tSU;STO on the same count), so
 * the high is raised to 49 cycles and the bus runs slower, never faster. */
static void test_i2c_timing_raises_a_half_to_its_mode_minimum(void)
{
    tfw_rp_i2c_timing_t t;

    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_i2c_timing(12100000u, 100000u, &t));
    TEST_ASSERT_EQUAL_UINT32(72u, t.lcnt);
    TEST_ASSERT_EQUAL_UINT32(41u, t.hcnt);
    TEST_ASSERT_EQUAL_UINT32(49u, t.hcnt + t.spklen + 7u);
    TEST_ASSERT_EQUAL_UINT32(122u, (t.lcnt + 1u) + (t.hcnt + t.spklen + 7u));
}

static void test_i2c_timing_clamps_to_the_minimum_counts(void)
{
    tfw_rp_i2c_timing_t t;

    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_i2c_timing(12000000u, 1000000u, &t));
    TEST_ASSERT_EQUAL_UINT32(9u, t.lcnt);    /* SPKLEN + 8 */
    TEST_ASSERT_EQUAL_UINT32(7u, t.hcnt);    /* SPKLEN + 6 */
}

static void test_i2c_timing_spike_length_at_125mhz(void)
{
    tfw_rp_i2c_timing_t t;

    TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_i2c_timing(125000000u, 400000u, &t));
    TEST_ASSERT_EQUAL_UINT32(7u, t.spklen);  /* ceil(50 ns * 125 MHz) */
    TEST_ASSERT_EQUAL_UINT32(187u, t.lcnt);
    TEST_ASSERT_EQUAL_UINT32(111u, t.hcnt);
}

static void test_i2c_timing_refuses_what_it_cannot_make(void)
{
    tfw_rp_i2c_timing_t t;

    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_i2c_timing(12000000u, 0u, &t));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_i2c_timing(12000000u, 1000001u, &t));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_i2c_timing(12000000u, 1u, &t));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_i2c_timing(0u, 400000u, &t));
}

/* [RP-DS] §12.3.4.6.1: the bit rate is clk / (CPSDVSR * (1 + SCR)). */
static void test_spi_divisors_from_12mhz(void)
{
    static const struct { uint32_t hz, cpsr, scr; } k[] = {
        {  3000000u, 2u,   1u   },  /* / 4 */
        {   750000u, 2u,   7u   },  /* / 16 */
        {    93750u, 2u,   63u  },  /* / 128 */
        {  5000000u, 2u,   1u   },  /* not a divisor: 3 MHz, the next below */
        {  6000000u, 2u,   0u   },  /* the fastest */
        { 20000000u, 2u,   0u   },  /* faster than the part: the fastest */
        {    23438u, 2u,   255u },  /* the last rate the prescale of 2 makes */
        {    23437u, 4u,   128u },  /* 12 MHz / 516, 23256 Hz */
        {      185u, 254u, 255u },  /* 12 MHz / 65024, the slowest */
    };
    uint32_t cpsr;
    uint32_t scr;
    unsigned i;

    for (i = 0u; i < sizeof k / sizeof k[0]; i++) {
        cpsr = 0u;
        scr  = 0xA5A5u;
        TEST_ASSERT_EQUAL_UINT8(1u, tfw_rp_spi_divisors(12000000u, k[i].hz, &cpsr, &scr));
        TEST_ASSERT_EQUAL_UINT32(k[i].cpsr, cpsr);
        TEST_ASSERT_EQUAL_UINT32(k[i].scr, scr);
    }
    /* Slower than the part, no rate and no clock: both left as they were. */
    cpsr = 0xA5u;
    scr  = 0x5Au;
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_spi_divisors(12000000u, 184u, &cpsr, &scr));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_spi_divisors(12000000u, 0u, &cpsr, &scr));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_rp_spi_divisors(0u, 3000000u, &cpsr, &scr));
    TEST_ASSERT_EQUAL_UINT32(0xA5u, cpsr);
    TEST_ASSERT_EQUAL_UINT32(0x5Au, scr);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_image_def_is_the_minimal_secure_arm_exe_block);
    RUN_TEST(test_signed_image_def_equals_its_vector);
    RUN_TEST(test_the_load_map_covers_the_image_and_the_block_up_to_the_signature);
    RUN_TEST(test_signed_image_def_refuses_a_block_outside_its_image);
    RUN_TEST(test_xosc_startup_delay_for_the_12mhz_crystal);
    RUN_TEST(test_uart_divisors_at_115200_from_12mhz);
    RUN_TEST(test_uart_divisors_at_9600_from_12mhz);
    RUN_TEST(test_uart_divisors_match_the_datasheet_worked_example);
    RUN_TEST(test_uart_divisors_refuse_what_the_part_cannot_make);
    RUN_TEST(test_uart_divisors_at_the_edges_of_the_integer_range);
    RUN_TEST(test_uart_divisors_refuse_a_fraction_on_the_largest_integer);
    RUN_TEST(test_pad_value_input_and_output);
    RUN_TEST(test_pad_value_input_pullup);
    RUN_TEST(test_i2c_timing_fast_mode_at_12mhz);
    RUN_TEST(test_i2c_timing_standard_mode_at_12mhz);
    RUN_TEST(test_i2c_timing_raises_a_half_to_its_mode_minimum);
    RUN_TEST(test_i2c_timing_clamps_to_the_minimum_counts);
    RUN_TEST(test_i2c_timing_spike_length_at_125mhz);
    RUN_TEST(test_i2c_timing_refuses_what_it_cannot_make);
    RUN_TEST(test_spi_divisors_from_12mhz);
    return UNITY_END();
}
