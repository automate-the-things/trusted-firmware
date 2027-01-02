/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The build's SUIT emitter (tools/suit-emit/, issue #78) against the literal
 * vectors: the same image, sequence and board must give the same manifest,
 * the same to-be-signed bytes and -- around the vectors' signature -- the
 * same envelope, byte for byte. Built with the ATmega2560's profile, whose
 * class id the vectors carry.
 */
#include <string.h>
#include "unity.h"
#include "emit.h"
#include "tfw/config.h"
#include "suit_vectors.h"
#include "suit_hybrid_vectors.h"

/* Where the signature sits in SUIT_ENVELOPE; test_suit.c pins the offset. */
#define SIG_OFFSET 57u
/* The two in SUIT_HYBRID_ENVELOPE; test_suit_hybrid.c pins them. */
#define HYBRID_SIG_OFFSET    58u
#define HYBRID_PQ_SIG_OFFSET 137u
#define HYBRID_PQ_SIG_LEN    1776u
#define HSS_LMS              (-46)

static const uint8_t vendor[16]   = TFW_SUIT_VENDOR_ID;
static const uint8_t class_id[16] = TFW_SUIT_CLASS_ID;

void setUp(void) {}
void tearDown(void) {}

static void test_the_manifest_is_the_vectors(void)
{
    uint8_t out[256];
    size_t  n = tfw_suit_emit_manifest(out, sizeof out, SUIT_IMAGE_DIGEST,
                                       sizeof SUIT_IMAGE, 7u, vendor, class_id);

    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_MANIFEST, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_MANIFEST, out, sizeof SUIT_MANIFEST);
}

static void test_the_tbs_is_the_vectors(void)
{
    uint8_t out[128];
    size_t  n = tfw_suit_emit_tbs(out, sizeof out, SUIT_MANIFEST, sizeof SUIT_MANIFEST);

    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_TBS, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_TBS, out, sizeof SUIT_TBS);
}

static void test_the_envelope_is_the_vectors(void)
{
    uint8_t out[320];
    size_t  n = tfw_suit_emit_envelope(out, sizeof out, SUIT_MANIFEST, sizeof SUIT_MANIFEST,
                                       &SUIT_ENVELOPE[SIG_OFFSET]);

    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_ENVELOPE, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_ENVELOPE, out, sizeof SUIT_ENVELOPE);
}

/* draft-ietf-suit-manifest-38 §5.2, §8.3: the detached payload is the contents
 * of the first bstr of SUIT_Authentication, the SUIT_Digest array, under the
 * Sig_structure's own bstr head and no other; the COSE object carries nil. */
static void test_the_signed_payload_is_the_envelopes_digest_array(void)
{
    static const uint8_t digest_head[4] = { 0x82, 0x2f, 0x58, 0x20 };   /* [-16, bstr(32)] */
    uint8_t tbs[128];
    uint8_t e[320];
    size_t  t = tfw_suit_emit_tbs(tbs, sizeof tbs, SUIT_MANIFEST, sizeof SUIT_MANIFEST);
    size_t  n = tfw_suit_emit_envelope(e, sizeof e, SUIT_MANIFEST, sizeof SUIT_MANIFEST,
                                       &SUIT_ENVELOPE[SIG_OFFSET]);

    TEST_ASSERT_EQUAL_size_t(19u + 36u, t);
    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_ENVELOPE, n);
    TEST_ASSERT_EQUAL_HEX8(0x58u, tbs[17]);
    TEST_ASSERT_EQUAL_HEX8(36u, tbs[18]);
    TEST_ASSERT_EQUAL_MEMORY(digest_head, &tbs[19], sizeof digest_head);
    TEST_ASSERT_EQUAL_HEX8(36u, e[8]);
    TEST_ASSERT_EQUAL_MEMORY(&e[9], &tbs[19], 36u);
    TEST_ASSERT_EQUAL_HEX8(0xf6u, e[SIG_OFFSET - 3u]);
}

/* The CBOR heads wider than one byte (RFC 8949 §3): seq 0x0100 takes the
 * two-byte form 19 01 00, image size 0x01020304 the four-byte 1A 01 02 03 04.
 * Every other byte is the vector's, with the three bstr lengths each grown by
 * the bytes inside them: the manifest 0x62 -> 0x67, the common 0x5a -> 0x5d,
 * the shared sequence 0x51 -> 0x54. */
static void test_wide_heads_are_the_vectors_spliced(void)
{
    static const uint8_t head[26] = {
        0x58, 0x67, 0xa3, 0x01, 0x01, 0x02, 0x19, 0x01, 0x00, 0x03, 0x58, 0x5d,
        0xa2, 0x02, 0x81, 0x81, 0x41, 0x00, 0x04, 0x58, 0x54, 0x82, 0x14, 0xa4,
        0x01, 0x50,
    };
    static const uint8_t tail[5] = { 0x1a, 0x01, 0x02, 0x03, 0x04 };
    static const uint8_t vector_tail[3] = { 0x0e, 0x18, 0x40 };
    uint8_t out[256];
    size_t  n = tfw_suit_emit_manifest(out, sizeof out, SUIT_IMAGE_DIGEST,
                                       0x01020304uL, 0x0100u, vendor, class_id);

    /* The vector ends in key 14 and the 64-byte image's size, 18 40. */
    TEST_ASSERT_EQUAL_MEMORY(vector_tail, &SUIT_MANIFEST[97], sizeof vector_tail);
    TEST_ASSERT_EQUAL_size_t(105u, n);
    TEST_ASSERT_EQUAL_MEMORY(head, out, sizeof head);
    TEST_ASSERT_EQUAL_MEMORY(&SUIT_MANIFEST[24], &out[26], 74u);
    TEST_ASSERT_EQUAL_MEMORY(tail, &out[100], sizeof tail);
}

/* The integrated-payload envelope: the policy class is not a board's, so it is
 * spelled here; UUIDv5(vendor, "atmega2560/policy"). */
static const uint8_t policy_class[16] = {
    0xd3, 0x7d, 0x83, 0xb8, 0x9b, 0xb6, 0x52, 0x35,
    0x99, 0xae, 0x46, 0xe1, 0x79, 0xd5, 0x11, 0x99,
};

static void test_the_integrated_manifest_is_the_vectors(void)
{
    uint8_t out[256];
    size_t  n = tfw_suit_emit_manifest_integrated(out, sizeof out, SUIT_POLICY_DIGEST,
                                                  sizeof SUIT_POLICY_BODY, 3u, vendor,
                                                  policy_class, "#policy");

    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_POLICY_MANIFEST, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_POLICY_MANIFEST, out, sizeof SUIT_POLICY_MANIFEST);
    n = tfw_suit_emit_tbs(out, sizeof out, SUIT_POLICY_MANIFEST, sizeof SUIT_POLICY_MANIFEST);
    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_POLICY_TBS, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_POLICY_TBS, out, sizeof SUIT_POLICY_TBS);
}

static void test_the_integrated_envelopes_are_the_vectors(void)
{
    uint8_t out[320];
    size_t  n = tfw_suit_emit_envelope_integrated(out, sizeof out, SUIT_POLICY_MANIFEST,
                                                  sizeof SUIT_POLICY_MANIFEST,
                                                  &SUIT_POLICY_ENVELOPE[SIG_OFFSET], "#policy",
                                                  SUIT_POLICY_BODY, sizeof SUIT_POLICY_BODY);

    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_POLICY_ENVELOPE, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_POLICY_ENVELOPE, out, sizeof SUIT_POLICY_ENVELOPE);
    n = tfw_suit_emit_envelope(out, sizeof out, SUIT_POLICY_MANIFEST, sizeof SUIT_POLICY_MANIFEST,
                               &SUIT_POLICY_ENVELOPE[SIG_OFFSET]);
    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_POLICY_ENVELOPE_DETACHED, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_POLICY_ENVELOPE_DETACHED, out,
                             sizeof SUIT_POLICY_ENVELOPE_DETACHED);
}

static void test_an_integrated_buffer_too_small_writes_nothing_it_claims(void)
{
    uint8_t out[sizeof SUIT_POLICY_ENVELOPE];

    TEST_ASSERT_EQUAL_size_t(0u, tfw_suit_emit_manifest_integrated(
                                     out, sizeof SUIT_POLICY_MANIFEST - 1u, SUIT_POLICY_DIGEST,
                                     sizeof SUIT_POLICY_BODY, 3u, vendor, policy_class,
                                     "#policy"));
    TEST_ASSERT_EQUAL_size_t(0u, tfw_suit_emit_envelope_integrated(
                                     out, sizeof SUIT_POLICY_ENVELOPE - 1u, SUIT_POLICY_MANIFEST,
                                     sizeof SUIT_POLICY_MANIFEST,
                                     &SUIT_POLICY_ENVELOPE[SIG_OFFSET], "#policy",
                                     SUIT_POLICY_BODY, sizeof SUIT_POLICY_BODY));
}

/* ---- a hybrid board's second block -------------------------------------- */

static void test_the_post_quantum_tbs_names_the_boards_algorithm(void)
{
    uint8_t out[128], other[sizeof SUIT_HYBRID_TBS_PQ];
    size_t  n = tfw_suit_emit_tbs_pq(out, sizeof out, SUIT_MANIFEST, sizeof SUIT_MANIFEST, HSS_LMS);

    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_HYBRID_TBS_PQ, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_HYBRID_TBS_PQ, out, sizeof SUIT_HYBRID_TBS_PQ);

    /* Another algorithm changes the protected header's last byte and no other. */
    memcpy(other, SUIT_HYBRID_TBS_PQ, sizeof other);
    TEST_ASSERT_EQUAL_HEX8(0x2Du, other[16]);
    other[16] = 0x30u;
    n = tfw_suit_emit_tbs_pq(out, sizeof out, SUIT_MANIFEST, sizeof SUIT_MANIFEST, -49);
    TEST_ASSERT_EQUAL_size_t(sizeof other, n);
    TEST_ASSERT_EQUAL_MEMORY(other, out, sizeof other);

    /* A classical board's 0 names none, and a short buffer holds none. */
    TEST_ASSERT_EQUAL_size_t(0u, tfw_suit_emit_tbs_pq(out, sizeof out, SUIT_MANIFEST,
                                                      sizeof SUIT_MANIFEST, 0));
    TEST_ASSERT_EQUAL_size_t(0u, tfw_suit_emit_tbs_pq(out, sizeof SUIT_HYBRID_TBS_PQ - 1u,
                                                      SUIT_MANIFEST, sizeof SUIT_MANIFEST,
                                                      HSS_LMS));
}

/* Both signatures cover one SUIT_Digest: behind the protected header, the two
 * spans are the same empty external data and the same payload. */
static void test_the_two_tbs_hold_the_same_digest(void)
{
    uint8_t es[128], pq[128];
    size_t  e = tfw_suit_emit_tbs(es, sizeof es, SUIT_MANIFEST, sizeof SUIT_MANIFEST);
    size_t  p = tfw_suit_emit_tbs_pq(pq, sizeof pq, SUIT_MANIFEST, sizeof SUIT_MANIFEST, HSS_LMS);

    TEST_ASSERT_EQUAL_size_t(16u + 39u, e);
    TEST_ASSERT_EQUAL_size_t(17u + 39u, p);
    TEST_ASSERT_EQUAL_MEMORY(&es[16], &pq[17], 39u);
    TEST_ASSERT_EQUAL_MEMORY(&SUIT_HYBRID_ENVELOPE[10], &pq[20], 36u);
}

static size_t hybrid(uint8_t *out, size_t cap, int32_t alg, size_t pq_len)
{
    return tfw_suit_emit_envelope_hybrid(out, cap, SUIT_MANIFEST, sizeof SUIT_MANIFEST,
                                         &SUIT_HYBRID_ENVELOPE[HYBRID_SIG_OFFSET], alg,
                                         &SUIT_HYBRID_ENVELOPE[HYBRID_PQ_SIG_OFFSET], pq_len);
}

static void test_the_hybrid_envelope_is_the_vectors(void)
{
    uint8_t out[sizeof SUIT_HYBRID_ENVELOPE];
    size_t  n = hybrid(out, sizeof out, HSS_LMS, HYBRID_PQ_SIG_LEN);

    TEST_ASSERT_EQUAL_size_t(sizeof SUIT_HYBRID_ENVELOPE, n);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_HYBRID_ENVELOPE, out, sizeof SUIT_HYBRID_ENVELOPE);
}

static void test_a_hybrid_envelope_lacking_a_part_is_not_written(void)
{
    uint8_t out[sizeof SUIT_HYBRID_ENVELOPE];

    TEST_ASSERT_EQUAL_size_t(0u, hybrid(out, sizeof out - 1u, HSS_LMS, HYBRID_PQ_SIG_LEN));
    TEST_ASSERT_EQUAL_size_t(0u, hybrid(out, sizeof out, HSS_LMS, 0u));
    TEST_ASSERT_EQUAL_size_t(0u, hybrid(out, sizeof out, 0, HYBRID_PQ_SIG_LEN));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_integrated_manifest_is_the_vectors);
    RUN_TEST(test_the_integrated_envelopes_are_the_vectors);
    RUN_TEST(test_an_integrated_buffer_too_small_writes_nothing_it_claims);
    RUN_TEST(test_the_manifest_is_the_vectors);
    RUN_TEST(test_the_tbs_is_the_vectors);
    RUN_TEST(test_the_envelope_is_the_vectors);
    RUN_TEST(test_the_signed_payload_is_the_envelopes_digest_array);
    RUN_TEST(test_wide_heads_are_the_vectors_spliced);
    RUN_TEST(test_the_post_quantum_tbs_names_the_boards_algorithm);
    RUN_TEST(test_the_two_tbs_hold_the_same_digest);
    RUN_TEST(test_the_hybrid_envelope_is_the_vectors);
    RUN_TEST(test_a_hybrid_envelope_lacking_a_part_is_not_written);
    return UNITY_END();
}
