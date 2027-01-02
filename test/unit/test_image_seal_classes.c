/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * image-seal classes, the signature class record, over streams seal.c lays
 * out around the envelopes of testdata/. Built twice, for the 2560 and for it
 * as a hybrid board: each build records its own class's stream and refuses the
 * other's. main.c is compiled in with its main renamed, and the files are in a
 * fresh mkdtemp directory.
 */
#define _DEFAULT_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "unity.h"
#include "suit_hybrid_vectors.h"
#include "suit_vectors.h"

/* By its path from here: -Isrc would find the firmware's src/main.c first. */
#define main tfw_image_seal_main
#include "../../tools/image-seal/main.c"
#undef main

/* verify_p256_soft.c, linked as for test_image_seal, reads the key slot;
 * nothing here verifies, so the slot stays zero. */
uint8_t tfw_boot_p256_key[64];

#define IMG_LEN  300u
#define PATH_LEN 256u
#define TRAILER_ENTRY \
    "    {\"covers\": \"trailer\", \"algorithm\": \"ECDSA-SHA256\", \"class\": \"classical\"}"

static const int board_is_hybrid = TFW_SUIT_PQ_ALG != 0;

static char     dir[PATH_LEN], p_stream[PATH_LEN], p_record[PATH_LEN];
static uint8_t  img[IMG_LEN];
static uint8_t  stream[IMG_LEN + 2u + TFW_SUIT_ENVELOPE_LIMIT + TFW_OTA_PAGE_MAX];
static uint32_t stream_len;

static void put(const char *path, const void *buf, size_t n)
{
    FILE *f = fopen(path, "wb");

    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_size_t(n, fwrite(buf, 1u, n, f));
    TEST_ASSERT_EQUAL_INT(0, fclose(f));
}

/* A signed stream of the image and `env`, in `stream`. */
static void sealed(const uint8_t *env, uint16_t env_len)
{
    uint8_t tbs[TFW_BOOT_TR_SIGNED_LEN], sig[TFW_BOOT_SIG_LEN], trailer[TFW_BOOT_TRAILER_LEN];

    memset(sig, 0x5A, sizeof sig);
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_seal_tbs(img, IMG_LEN, 7u, 0u, tbs));
    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_seal_trailer(img, IMG_LEN, tbs, sig, trailer));
    stream_len = tfw_seal_stream_len(IMG_LEN, env_len);
    TEST_ASSERT_LESS_OR_EQUAL_size_t(sizeof stream, stream_len);
    tfw_seal_stream(img, IMG_LEN, env, env_len, trailer, stream);
}

/* A stream that carries the board's own class of envelope. */
static void sealed_for_board(void)
{
    if (board_is_hybrid) {
        sealed(SUIT_HYBRID_ENVELOPE, sizeof SUIT_HYBRID_ENVELOPE);
    } else {
        sealed(SUIT_ENVELOPE, sizeof SUIT_ENVELOPE);
    }
}

/* image-seal classes over the first `len` bytes of `stream`, where an earlier
 * run left a record. */
static int classes(uint32_t len)
{
    char  verb[] = "classes", name[] = "image-seal";
    char *argv[] = { name, verb, p_stream, p_record, NULL };

    put(p_stream, stream, len);
    put(p_record, "stale", 5u);
    return tfw_image_seal_main(4, argv);
}

static void assert_record(const char *want)
{
    char   got[512];
    FILE  *f;
    size_t n;

    TEST_ASSERT_EQUAL_INT(0, classes(stream_len));
    f = fopen(p_record, "rb");
    TEST_ASSERT_NOT_NULL(f);
    n = fread(got, 1u, sizeof got - 1u, f);
    fclose(f);
    got[n] = '\0';
    TEST_ASSERT_EQUAL_STRING(want, got);
}

static void assert_no_record(uint32_t len, const char *why)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, classes(len), why);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, access(p_record, F_OK), why);
}

void setUp(void)
{
    size_t i;

    snprintf(dir, sizeof dir, "/tmp/tfw-image-seal-classes-XXXXXX");
    TEST_ASSERT_NOT_NULL(mkdtemp(dir));
    TEST_ASSERT_TRUE(snprintf(p_stream, PATH_LEN, "%.200s/image.stream", dir) > 0);
    TEST_ASSERT_TRUE(snprintf(p_record, PATH_LEN, "%.200s/image.signatures.json", dir) > 0);
    for (i = 0u; i < sizeof img; i++) {
        img[i] = (uint8_t)(i * 7u + 1u);
    }
}

void tearDown(void)
{
    unlink(p_stream);
    unlink(p_record);
    rmdir(dir);
}

void test_a_hybrid_stream_names_the_pair_and_the_trailer(void)
{
    sealed(SUIT_HYBRID_ENVELOPE, sizeof SUIT_HYBRID_ENVELOPE);
    if (!board_is_hybrid) {
        assert_no_record(stream_len, "a classical board reads no pair");
        return;
    }
    assert_record("{\n  \"signatures\": [\n" TRAILER_ENTRY ",\n"
                  "    {\"covers\": \"manifest\", \"algorithm\": \"ECDSA-SHA256+HSS-LMS\","
                  " \"class\": \"hybrid\"}\n  ]\n}\n");
}

void test_a_classical_stream_says_classical(void)
{
    sealed(SUIT_ENVELOPE, sizeof SUIT_ENVELOPE);
    if (board_is_hybrid) {
        assert_no_record(stream_len, "a hybrid board reads no single signature");
        return;
    }
    assert_record("{\n  \"signatures\": [\n" TRAILER_ENTRY ",\n"
                  "    {\"covers\": \"manifest\", \"algorithm\": \"ECDSA-SHA256\","
                  " \"class\": \"classical\"}\n  ]\n}\n");
}

void test_a_stream_without_an_envelope_names_the_trailer_alone(void)
{
    sealed(NULL, 0u);
    assert_record("{\n  \"signatures\": [\n" TRAILER_ENTRY "\n  ]\n}\n");
}

void test_a_stream_that_does_not_parse_writes_no_record(void)
{
    uint32_t trailer, last_pad;

    sealed_for_board();
    trailer  = stream_len - TFW_BOOT_TRAILER_LEN;
    last_pad = trailer - 1u;

    assert_no_record(0u, "an empty file");
    assert_no_record(TFW_BOOT_TRAILER_LEN, "no more than a trailer");
    assert_no_record(stream_len - 1u, "cut short");

    stream[trailer] ^= 1u;
    assert_no_record(stream_len, "no trailer magic");
    stream[trailer] ^= 1u;

    stream[trailer + 6u] ^= 1u;
    assert_no_record(stream_len, "another board's trailer");
    stream[trailer + 6u] ^= 1u;

    stream[last_pad] = 0u;
    assert_no_record(stream_len, "padding that is not erased");
    stream[last_pad] = 0xFFu;

    stream[IMG_LEN + 1u] ^= 0x80u;
    assert_no_record(stream_len, "an envelope length past the trailer");
    stream[IMG_LEN + 1u] ^= 0x80u;

    stream[IMG_LEN + 2u] ^= 1u;
    assert_no_record(stream_len, "no envelope tag");
    stream[IMG_LEN + 2u] ^= 1u;

    /* A whole page more of padding, the trailer last: no sealer's layout. */
    memmove(&stream[trailer + TFW_OTA_PAGE_MAX], &stream[trailer], TFW_BOOT_TRAILER_LEN);
    memset(&stream[trailer], 0xFF, TFW_OTA_PAGE_MAX);
    assert_no_record(stream_len + TFW_OTA_PAGE_MAX, "a page too long");

    sealed(NULL, 0u);
    stream[IMG_LEN]      = 0u;
    stream[IMG_LEN + 1u] = 0u;
    assert_no_record(stream_len, "an envelope of no bytes");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_hybrid_stream_names_the_pair_and_the_trailer);
    RUN_TEST(test_a_classical_stream_says_classical);
    RUN_TEST(test_a_stream_without_an_envelope_names_the_trailer_alone);
    RUN_TEST(test_a_stream_that_does_not_parse_writes_no_record);
    return UNITY_END();
}
