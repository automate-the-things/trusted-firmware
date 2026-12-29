/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The reader of an MCUboot image's length and security counter
 * (src/tz/mcuboot_image.c, #1692), over images composed here from the layout
 * its header cites.
 *
 * A fault is one change to an image that reads. Each is made so that a reader
 * without its check would find a whole image all the same.
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "boot_platform.h"
#include "../../src/tz/mcuboot_image.h"

/* A header larger than the bytes it uses, as imgtool pads one. */
#define HDR_SIZE  48u
#define PAYLOAD   20u
#define COUNTER   0x01020304ul
/* Entries the reader has no use for: a dependency, and MCUboot's own hash. */
#define TLV_OTHER 0x40u
#define TLV_HASH  0x10u

/* The areas' offsets and lengths in the image compose() makes. */
#define PROT_AT   (HDR_SIZE + PAYLOAD)
#define OTHER_AT  (PROT_AT + TFW_MCUBOOT_TLV_LEN)
#define CNT_AT    (OTHER_AT + TFW_MCUBOOT_TLV_LEN + 2u)
#define REST_AT   (CNT_AT + TFW_MCUBOOT_TLV_LEN + 4u)
#define PROT_LEN  (REST_AT - PROT_AT)
#define REST_LEN  (2u * TFW_MCUBOOT_TLV_LEN + 4u)
#define IMAGE_LEN (REST_AT + REST_LEN)

static uint8_t image[IMAGE_LEN + 16u];

static void put_tlv(uint32_t at, uint16_t type, uint32_t len)
{
    tfw_boot_wr_u16(&image[at], type);
    tfw_boot_wr_u16(&image[at + 2u], (uint16_t)len);
}

static void compose(void)
{
    memset(image, 0xA5, sizeof image);
    tfw_boot_wr_u32(&image[TFW_MCUBOOT_HDR_MAGIC], TFW_MCUBOOT_MAGIC);
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_SIZE], HDR_SIZE);
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_PROT_SIZE], PROT_LEN);
    tfw_boot_wr_u32(&image[TFW_MCUBOOT_HDR_IMG_SIZE], PAYLOAD);
    put_tlv(PROT_AT, TFW_MCUBOOT_TLV_PROT_MAGIC, PROT_LEN);
    put_tlv(OTHER_AT, TLV_OTHER, 2u);
    put_tlv(CNT_AT, TFW_MCUBOOT_TLV_SEC_CNT, 4u);
    tfw_boot_wr_u32(&image[CNT_AT + TFW_MCUBOOT_TLV_LEN], COUNTER);
    put_tlv(REST_AT, TFW_MCUBOOT_TLV_MAGIC, REST_LEN);
    put_tlv(REST_AT + TFW_MCUBOOT_TLV_LEN, TLV_HASH, 4u);
}

/* The image read with the bytes from..to as its tail. */
static void assert_reads(uint32_t from, uint32_t to)
{
    tfw_mcuboot_image_t got = { 0u, 0u };

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_mcuboot_read(image, &image[from], from, to - from, &got));
    TEST_ASSERT_EQUAL_UINT32(IMAGE_LEN, got.len);
    TEST_ASSERT_EQUAL_HEX32(COUNTER, got.counter);
}

/* Refused, and the image is whole again after. */
static void assert_refused(uint32_t from, uint32_t to)
{
    tfw_mcuboot_image_t got = { 1u, 2u };

    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_CRYPTO,
                           tfw_mcuboot_read(image, &image[from], from, to - from, &got));
    TEST_ASSERT_EQUAL_UINT32(1u, got.len);
    TEST_ASSERT_EQUAL_UINT32(2u, got.counter);
    compose();
}

void setUp(void) { compose(); }
void tearDown(void) {}

static void test_reads_the_length_and_the_security_counter(void)
{
    /* The whole image, its areas alone, and bytes after it. */
    assert_reads(0u, IMAGE_LEN);
    assert_reads(PROT_AT, IMAGE_LEN);
    assert_reads(PROT_AT - 1u, sizeof image);

    /* The smallest header. */
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_SIZE], TFW_MCUBOOT_HDR_LEN);
    tfw_boot_wr_u32(&image[TFW_MCUBOOT_HDR_IMG_SIZE], PROT_AT - TFW_MCUBOOT_HDR_LEN);
    assert_reads(0u, IMAGE_LEN);

    /* Of two counters the first, as MCUboot takes it. */
    compose();
    put_tlv(PROT_AT, TFW_MCUBOOT_TLV_PROT_MAGIC, PROT_LEN + 8u);
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_PROT_SIZE], PROT_LEN + 8u);
    put_tlv(REST_AT, TFW_MCUBOOT_TLV_SEC_CNT, 4u);
    tfw_boot_wr_u32(&image[REST_AT + TFW_MCUBOOT_TLV_LEN], COUNTER + 1u);
    put_tlv(REST_AT + 8u, TFW_MCUBOOT_TLV_MAGIC, TFW_MCUBOOT_TLV_LEN);
    assert_reads(0u, IMAGE_LEN);
}

static void test_refuses_each_structural_fault(void)
{
    uint8_t             cut[TFW_MCUBOOT_TLV_LEN - 1u];
    tfw_mcuboot_image_t got;

    /* The header. */
    image[TFW_MCUBOOT_HDR_MAGIC] ^= 1u;
    assert_refused(0u, IMAGE_LEN);
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_SIZE], TFW_MCUBOOT_HDR_LEN - 1u);
    tfw_boot_wr_u32(&image[TFW_MCUBOOT_HDR_IMG_SIZE], PROT_AT - TFW_MCUBOOT_HDR_LEN + 1u);
    assert_refused(0u, IMAGE_LEN);
    /* Sizes whose sum wraps to where the areas are. */
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_SIZE], PROT_AT + 1u);
    tfw_boot_wr_u32(&image[TFW_MCUBOOT_HDR_IMG_SIZE], UINT32_MAX);
    assert_refused(0u, IMAGE_LEN);
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_PROT_SIZE], 0u);
    assert_refused(0u, IMAGE_LEN);

    /* Areas that start before the tail, and each part of them past its end. */
    assert_refused(PROT_AT + 1u, IMAGE_LEN);
    assert_refused(0u, PROT_AT - 1u);
    assert_refused(0u, REST_AT - 1u);
    assert_refused(0u, REST_AT + TFW_MCUBOOT_TLV_LEN - 1u);
    assert_refused(0u, IMAGE_LEN - 1u);
    /* A tail that ends within an area's start, in a buffer of that size: the
     * sanitized run sees a read past it. */
    memcpy(cut, &image[PROT_AT], sizeof cut);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_CRYPTO,
                           tfw_mcuboot_read(image, cut, PROT_AT, sizeof cut, &got));

    /* The areas' magics, and a total shorter than the area's own start. */
    image[PROT_AT] ^= 1u;
    assert_refused(0u, IMAGE_LEN);
    image[REST_AT] ^= 1u;
    assert_refused(0u, IMAGE_LEN);
    put_tlv(REST_AT, TFW_MCUBOOT_TLV_MAGIC, TFW_MCUBOOT_TLV_LEN - 1u);
    assert_refused(0u, IMAGE_LEN);

    /* No protected area, so no counter that is signed. */
    put_tlv(PROT_AT, TFW_MCUBOOT_TLV_MAGIC, PROT_LEN);
    tfw_boot_wr_u16(&image[TFW_MCUBOOT_HDR_PROT_SIZE], 0u);
    assert_refused(0u, IMAGE_LEN);
    /* A protected area without one, and one whose length is not a counter's. */
    put_tlv(CNT_AT, TLV_OTHER, 4u);
    assert_refused(0u, IMAGE_LEN);
    put_tlv(CNT_AT, TFW_MCUBOOT_TLV_SEC_CNT, 3u);
    assert_refused(0u, IMAGE_LEN);
    /* An entry that runs past the protected area, up to a counter in the other. */
    put_tlv(CNT_AT, TLV_OTHER, 4u + TFW_MCUBOOT_TLV_LEN);
    put_tlv(REST_AT + TFW_MCUBOOT_TLV_LEN, TFW_MCUBOOT_TLV_SEC_CNT, 4u);
    assert_refused(0u, IMAGE_LEN);

    assert_reads(0u, IMAGE_LEN);
}

/* The protected area with its counter first, and after it an entry that says
 * its data is len bytes long. Two are there. */
static void counter_first(uint32_t len)
{
    put_tlv(OTHER_AT, TFW_MCUBOOT_TLV_SEC_CNT, 4u);
    tfw_boot_wr_u32(&image[OTHER_AT + TFW_MCUBOOT_TLV_LEN], COUNTER);
    put_tlv(REST_AT - TFW_MCUBOOT_TLV_LEN - 2u, TLV_OTHER, len);
}

static void test_refuses_a_malformed_entry_in_either_area(void)
{
    /* After the counter: one past the area's end, and one that leaves bytes too
     * few for another entry. */
    counter_first(2u);
    assert_reads(0u, IMAGE_LEN);
    counter_first(3u);
    assert_refused(0u, IMAGE_LEN);
    counter_first(1u);
    assert_refused(0u, IMAGE_LEN);
    counter_first(UINT16_MAX);
    assert_refused(0u, IMAGE_LEN);

    /* The area that is not signed, where nothing is read but the length. */
    put_tlv(REST_AT + TFW_MCUBOOT_TLV_LEN, TLV_HASH, 5u);
    assert_refused(0u, sizeof image);
    put_tlv(REST_AT + TFW_MCUBOOT_TLV_LEN, TLV_HASH, 3u);
    assert_refused(0u, sizeof image);
    put_tlv(REST_AT + TFW_MCUBOOT_TLV_LEN, TLV_HASH, UINT16_MAX);
    assert_refused(0u, sizeof image);

    /* An entry of no data is whole, and so is a counter there: it is not the
     * one that is read. */
    put_tlv(REST_AT + TFW_MCUBOOT_TLV_LEN, TLV_HASH, 0u);
    put_tlv(REST_AT + 2u * TFW_MCUBOOT_TLV_LEN, TLV_HASH, 0u);
    assert_reads(0u, IMAGE_LEN);
    compose();
    put_tlv(REST_AT + TFW_MCUBOOT_TLV_LEN, TFW_MCUBOOT_TLV_SEC_CNT, 4u);
    assert_reads(0u, IMAGE_LEN);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reads_the_length_and_the_security_counter);
    RUN_TEST(test_refuses_each_structural_fault);
    RUN_TEST(test_refuses_a_malformed_entry_in_either_area);
    return UNITY_END();
}
