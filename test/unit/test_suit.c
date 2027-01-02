/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The SUIT manifest reader and its activation gate (issue #78), against the
 * software element holding the vectors' public key in the image-signing slot
 * -- so every signature here is checked by real ECDSA, the element tier's own
 * path, and not by a flag.
 *
 * Built with the ATmega2560's profile (mk/host.mk): the 2560 is the board that
 * links the reader, and the vectors carry its class id.
 *
 * Every refusal by the gate is held to the same three facts: its status, an
 * OTA state of FAILED, and tfw_boot_trial_activate then refusing, so nothing
 * is PENDING and no boot request has been written. A refusal by the reader
 * alone (tfw_suit_read) is held to its status, and assert_field_refused's to
 * an untouched *out as well.
 */
#include <string.h>
#include "unity.h"
#include "atecc.h"
#include "atecc608a_model.h"
#include "tfw/crypto.h"
#include "tfw/boot.h"
#include "boot_trial.h"
#include "suit.h"
#include "suit_vectors.h"

static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];
uint8_t *tfw_hal_handoff_block(void) { return test_handoff; }

static tfw_boot_platform_t plat;
static tfw_boot_trailer_t  tr;
static uint8_t             env[TFW_SUIT_ENVELOPE_MAX + 8u];

/* Where the signature sits in SUIT_ENVELOPE: tag, map, key, the auth bstr's
 * two-byte head, the array head, the 38-byte manifest digest, the COSE bstr's
 * head, then eight bytes of COSE before the signature's own two-byte head. */
#define SIG_OFFSET 57u

void setUp(void)
{
    tfw_model_reset();
    memset(test_handoff, 0, sizeof test_handoff);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, SUIT_PUB);

    memset(&plat, 0, sizeof plat);
    plat.ota_state  = TFW_BOOT_OTA_RECEIVING;
    plat.boot_state = TFW_BOOT_STATE_GOOD;

    memset(&tr, 0, sizeof tr);
    tr.image_version = 7u;
    tr.image_len     = sizeof SUIT_IMAGE;
    tr.board_id      = TFW_BOARD_ID;
    memcpy(tr.measurement, SUIT_IMAGE_DIGEST, sizeof tr.measurement);

    memcpy(env, SUIT_ENVELOPE, sizeof SUIT_ENVELOPE);
}

void tearDown(void) {}

static tfw_status_t gate(const uint8_t *e, uint16_t len, const uint8_t *digest, uint32_t size)
{
    return tfw_suit_gate(&plat, &tr, digest, size, e, len);
}

/* A refusal leaves nothing to activate and no request written. */
static void assert_refused_before_activation(void)
{
    static const uint8_t zero[TFW_BOOT_HANDOFF_LEN] = { 0u };

    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_FAILED, plat.ota_state);
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE,
                      tfw_boot_trial_activate(&plat, SUIT_IMAGE_DIGEST, NULL));
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_FAILED, plat.ota_state);
    TEST_ASSERT_EQUAL_MEMORY(zero, test_handoff, sizeof zero);
}

static void test_the_vectors_are_what_the_signature_offset_says(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x58u, SUIT_ENVELOPE[SIG_OFFSET - 2u]);
    TEST_ASSERT_EQUAL_HEX8(0x40u, SUIT_ENVELOPE[SIG_OFFSET - 1u]);
    TEST_ASSERT_EQUAL_HEX8(0x03u, SUIT_ENVELOPE[SIG_OFFSET + TFW_SIG_LEN]);
}

static void test_a_valid_envelope_reads(void)
{
    tfw_suit_manifest_t m;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read(SUIT_ENVELOPE, sizeof SUIT_ENVELOPE, &m));
    TEST_ASSERT_EQUAL_UINT32(7u, m.seq);
    TEST_ASSERT_EQUAL_UINT32(sizeof SUIT_IMAGE, m.image_size);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_IMAGE_DIGEST, m.image_digest, sizeof m.image_digest);
}

static void test_a_valid_envelope_passes_the_gate_and_activates(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                   sizeof SUIT_IMAGE));
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_VERIFIED, plat.ota_state);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_trial_activate(&plat, SUIT_IMAGE_DIGEST, NULL));
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_PENDING, plat.ota_state);
}

static void test_a_flipped_signature_byte_is_refused(void)
{
    env[SIG_OFFSET + 5u] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                           sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_tampered_manifest_byte_is_refused(void)
{
    env[sizeof SUIT_ENVELOPE - 1u] ^= 0x01u;     /* the image size, inside the manifest */
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                           sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_wrong_image_digest_is_refused(void)
{
    uint8_t staged[TFW_SUIT_DIGEST_LEN];

    memcpy(staged, SUIT_IMAGE_DIGEST, sizeof staged);
    staged[0] ^= 0x80u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, gate(env, sizeof SUIT_ENVELOPE, staged,
                                           sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_trailer_measurement_that_disagrees_is_refused(void)
{
    tr.measurement[31] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                           sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_wrong_size_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                          sizeof SUIT_IMAGE - 1u));
    assert_refused_before_activation();
}

/* A hybrid board's wrapper: the genuine ES256 block, then an HSS/LMS one, its
 * signature cut to keep the envelope inside this board's bound. A classical
 * image reads one block, whether the array counts the second or not. */
static void test_a_second_block_is_refused_on_a_classical_board(void)
{
    static const uint8_t second[11] = {   /* 18([ {1: -46}, {}, nil, bstr(64) ]) */
        0xD2u, 0x84u, 0x44u, 0xA1u, 0x01u, 0x38u, 0x2Du, 0xA0u, 0xF6u, 0x58u, 0x40u
    };
    const uint16_t end   = SIG_OFFSET + TFW_SIG_LEN;   /* of the first block */
    const uint16_t block = sizeof second + TFW_SIG_LEN;
    uint16_t       n     = end;

    env[n++] = 0x58u;
    env[n++] = (uint8_t)block;
    memcpy(&env[n], second, sizeof second);
    memset(&env[n + sizeof second], 0xA5, TFW_SIG_LEN);
    n = (uint16_t)(n + block);
    memcpy(&env[n], &SUIT_ENVELOPE[end], sizeof SUIT_ENVELOPE - end);
    n = (uint16_t)(n + sizeof SUIT_ENVELOPE - end);
    TEST_ASSERT_TRUE(n <= TFW_SUIT_ENVELOPE_MAX);
    TEST_ASSERT_EQUAL_HEX8(0x58u, env[4]);             /* the wrapper's length */
    env[5] = (uint8_t)(env[5] + 2u + block);

    TEST_ASSERT_EQUAL_HEX8(0x82u, env[6]);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, gate(env, n, SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
    env[6] = 0x83u;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, gate(env, n, SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_wrong_class_id_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED,
                      gate(SUIT_ENVELOPE_CLASS_328P, sizeof SUIT_ENVELOPE_CLASS_328P,
                           SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_trailer_for_another_board_is_refused(void)
{
    tr.board_id = (uint8_t)(TFW_BOARD_ID + 1u);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, gate(env, sizeof SUIT_ENVELOPE,
                                                SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_sequence_that_is_not_the_trailers_version_is_refused(void)
{
    tr.image_version = 8u;
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION, gate(env, sizeof SUIT_ENVELOPE,
                                                     SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_sequence_below_the_floor_is_refused(void)
{
    plat.rollback_floor = 8u;
    TEST_ASSERT_EQUAL(TFW_ERR_PROTECTED_REGION, gate(env, sizeof SUIT_ENVELOPE,
                                                     SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_sequence_at_the_floor_passes(void)
{
    plat.rollback_floor = 7u;
    TEST_ASSERT_EQUAL(TFW_OK, gate(env, sizeof SUIT_ENVELOPE,
                                   SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    TEST_ASSERT_EQUAL(TFW_BOOT_OTA_VERIFIED, plat.ota_state);
}

static void test_an_unknown_member_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED,
                      gate(SUIT_ENVELOPE_UNKNOWN, sizeof SUIT_ENVELOPE_UNKNOWN,
                           SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_trailing_byte_is_refused(void)
{
    env[sizeof SUIT_ENVELOPE] = 0x00u;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, gate(env, sizeof SUIT_ENVELOPE + 1u,
                                                SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_a_truncated_envelope_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, gate(env, sizeof SUIT_ENVELOPE - 1u,
                                          SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

/* Every prefix, not just the one byte short: a reader that trusted any length
 * would accept or overrun somewhere in here. */
static void test_every_prefix_is_refused(void)
{
    tfw_suit_manifest_t m;
    uint16_t            n;

    for (n = 0u; n < sizeof SUIT_ENVELOPE; n++) {
        TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_suit_read(SUIT_ENVELOPE, n, &m));
    }
}

static void test_an_oversized_length_is_refused(void)
{
    env[5] = 0xFFu;                               /* the auth wrapper's length */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, gate(env, sizeof SUIT_ENVELOPE,
                                          SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_an_eight_byte_length_is_refused(void)
{
    env[4] = 0x5Bu;                               /* bstr, 8-byte length */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, gate(env, sizeof SUIT_ENVELOPE,
                                          SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_an_envelope_past_the_bound_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, gate(env, TFW_SUIT_ENVELOPE_MAX + 1u,
                                          SUIT_IMAGE_DIGEST, sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

static void test_without_the_key_nothing_verifies(void)
{
    tfw_model_reset();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    tfw_model_set_verify_result(0u);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                       sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

/* suit.c cose_sign1, the kid branch: an unprotected header of {4: h'01'} is
 * read past. The header is outside what the signature covers, so the vector's
 * signature still verifies once the two enclosing lengths grow by three. */
static void test_a_kid_in_the_unprotected_header_reads(void)
{
    static const uint8_t kid_map[4] = { 0xA1u, 0x04u, 0x41u, 0x01u };   /* {4: h'01'} */
    tfw_suit_manifest_t  m;
    uint16_t             n = (uint16_t)(sizeof SUIT_ENVELOPE + 3u);

    TEST_ASSERT_TRUE(n <= TFW_SUIT_ENVELOPE_MAX);
    TEST_ASSERT_EQUAL_HEX8(0xA0u, SUIT_ENVELOPE[53]);   /* the empty map it replaces */
    memcpy(env, SUIT_ENVELOPE, 53u);
    memcpy(&env[53], kid_map, sizeof kid_map);
    memcpy(&env[57], &SUIT_ENVELOPE[54], sizeof SUIT_ENVELOPE - 54u);
    env[5]  = (uint8_t)(SUIT_ENVELOPE[5] + 3u);    /* the authentication wrapper */
    env[46] = (uint8_t)(SUIT_ENVELOPE[46] + 3u);   /* the COSE_Sign1 */

    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read(env, n, &m));
    TEST_ASSERT_EQUAL_UINT32(7u, m.seq);
}

/* Sign `n` to-be-signed bytes with a key the test holds, whose public half
 * takes the board's image slot, and put the signature in env. */
static void sign_over(const uint8_t *tbs, uint16_t n)
{
    uint8_t priv[32];
    uint8_t pub[64];
    uint8_t h[32];
    uint8_t i;

    for (i = 0u; i < sizeof priv; i++) {
        priv[i] = (uint8_t)(i + 1u);
    }
    TEST_ASSERT_EQUAL_INT(1, tfw_model_p256_public(priv, pub));
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, pub);

    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(tbs, n, h));
    TEST_ASSERT_EQUAL_INT(1, tfw_model_p256_sign(priv, h, &env[SIG_OFFSET]));
}

/* Re-digest the manifest at env[122..len) and re-sign that digest, so a
 * manifest edit reaches the manifest reader. */
static void resign_to(uint16_t len)
{
    static const uint8_t prefix[19] = {
        0x84u, 0x6Au, 'S', 'i', 'g', 'n', 'a', 't', 'u', 'r', 'e', '1',
        0x43u, 0xA1u, 0x01u, 0x26u, 0x40u, 0x58u, 0x24u
    };
    uint8_t tbs[sizeof prefix + 36u];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(&env[122], (uint16_t)(len - 122u), &env[13]));
    memcpy(tbs, prefix, sizeof prefix);
    memcpy(&tbs[sizeof prefix], &env[9], 36u);
    sign_over(tbs, sizeof tbs);
}

static void resign(void)
{
    resign_to(sizeof SUIT_ENVELOPE);
}

/* suit.c common, the components branch: a component identifier that is a
 * bstr where an array belongs is UNSUPPORTED. */
static void test_a_component_id_that_is_not_an_array_is_refused(void)
{
    tfw_suit_manifest_t m;

    TEST_ASSERT_EQUAL_HEX8(0x81u, env[135]);   /* [[h'00']]: the inner array */
    env[135] = 0x41u;
    resign();
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_suit_read(env, sizeof SUIT_ENVELOPE, &m));
}

/* The re-signing itself, so the refusal above is the manifest's and not the
 * signature's. */
static void test_a_resigned_envelope_reads(void)
{
    tfw_suit_manifest_t m;

    resign();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read(env, sizeof SUIT_ENVELOPE, &m));
}

/* One field inside the signed manifest, rewritten in place and re-signed, so
 * the refusal is the field check's and not the signature's. Every rewrite
 * keeps the manifest's length, so resign()'s offsets hold. A refused read
 * leaves *out as it found it. */
static void assert_field_refused(uint16_t off, uint8_t was, uint8_t now, tfw_status_t want)
{
    tfw_suit_manifest_t m;
    uint8_t             untouched[sizeof m];

    memcpy(env, SUIT_ENVELOPE, sizeof SUIT_ENVELOPE);
    TEST_ASSERT_EQUAL_HEX8(was, env[off]);
    env[off] = now;
    resign();
    memset(&m, 0xA5, sizeof m);
    memset(untouched, 0xA5, sizeof untouched);
    TEST_ASSERT_EQUAL(want, tfw_suit_read(env, sizeof SUIT_ENVELOPE, &m));
    TEST_ASSERT_EQUAL_MEMORY(untouched, &m, sizeof m);
}

/* suit.c manifest: {1: 1, 2: seq, 3: bstr(common)} at env[124]. */
static void test_a_manifest_that_is_not_a_three_member_map_is_refused(void)
{
    assert_field_refused(124u, 0xA3u, 0xA2u, TFW_ERR_UNSUPPORTED);
}

static void test_a_manifest_version_that_is_not_one_is_refused(void)
{
    assert_field_refused(125u, 0x01u, 0x04u, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(126u, 0x01u, 0x02u, TFW_ERR_UNSUPPORTED);   /* the value */
}

/* suit.c uint32_member, through the sequence number. */
static void test_a_sequence_that_is_not_an_unsigned_integer_is_refused(void)
{
    assert_field_refused(127u, 0x02u, 0x05u, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(128u, 0x07u, 0x1Bu, TFW_ERR_RANGE);         /* an 8-byte head */
    assert_field_refused(128u, 0x07u, 0x1Cu, TFW_ERR_UNSUPPORTED);   /* a reserved head */
    assert_field_refused(128u, 0x07u, 0x27u, TFW_ERR_UNSUPPORTED);   /* -8 */
}

static void test_a_common_member_that_is_not_a_bstr_is_refused(void)
{
    assert_field_refused(129u, 0x03u, 0x06u, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(130u, 0x58u, 0x18u, TFW_ERR_UNSUPPORTED);   /* a uint */
}

/* suit.c common: {2: [[h'00']], 4: bstr(shared sequence)} at env[132]. */
static void test_a_common_map_of_the_wrong_shape_is_refused(void)
{
    assert_field_refused(132u, 0xA2u, 0xA3u, TFW_ERR_UNSUPPORTED);
    assert_field_refused(133u, 0x02u, 0x03u, TFW_ERR_UNSUPPORTED);   /* the components key */
    assert_field_refused(134u, 0x81u, 0x82u, TFW_ERR_UNSUPPORTED);   /* two components */
}

static void test_a_component_id_of_no_parts_or_too_many_is_refused(void)
{
    assert_field_refused(135u, 0x81u, 0x9Cu, TFW_ERR_UNSUPPORTED);   /* a reserved head */
    assert_field_refused(135u, 0x81u, 0x80u, TFW_ERR_UNSUPPORTED);   /* no parts */
    assert_field_refused(135u, 0x81u, 0x85u, TFW_ERR_UNSUPPORTED);   /* five parts */
}

static void test_a_component_part_that_is_not_a_short_bstr_is_refused(void)
{
    assert_field_refused(136u, 0x41u, 0x51u, TFW_ERR_RANGE);         /* 17 bytes */
    assert_field_refused(136u, 0x41u, 0x01u, TFW_ERR_UNSUPPORTED);   /* a uint */
}

static void test_a_shared_sequence_member_that_is_not_a_bstr_is_refused(void)
{
    assert_field_refused(138u, 0x04u, 0x05u, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(139u, 0x58u, 0x18u, TFW_ERR_UNSUPPORTED);   /* a uint */
}

/* suit.c shared_seq: [20, {1: vendor, 2: class, 3: digest, 14: size}] at
 * env[141]. */
static void test_a_shared_sequence_of_the_wrong_shape_is_refused(void)
{
    assert_field_refused(141u, 0x82u, 0x83u, TFW_ERR_UNSUPPORTED);
    assert_field_refused(142u, 0x14u, 0x15u, TFW_ERR_UNSUPPORTED);   /* not override-parameters */
    assert_field_refused(143u, 0xA4u, 0xA5u, TFW_ERR_UNSUPPORTED);
}

/* suit.c bstr_fixed, through the vendor and class ids. */
static void test_a_vendor_id_that_is_not_sixteen_bytes_is_refused(void)
{
    assert_field_refused(144u, 0x01u, 0x04u, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(145u, 0x50u, 0x4Fu, TFW_ERR_UNSUPPORTED);   /* 15 bytes */
    assert_field_refused(145u, 0x50u, 0x10u, TFW_ERR_UNSUPPORTED);   /* a uint */
}

static void test_a_class_id_that_is_not_sixteen_bytes_is_refused(void)
{
    assert_field_refused(162u, 0x02u, 0x03u, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(163u, 0x50u, 0x4Fu, TFW_ERR_UNSUPPORTED);   /* 15 bytes */
    assert_field_refused(163u, 0x50u, 0x10u, TFW_ERR_UNSUPPORTED);   /* a uint */
}

/* suit.c suit_digest, through the image digest: [-16, bstr(32)]. */
static void test_an_image_digest_that_is_not_sha256_is_refused(void)
{
    assert_field_refused(180u, 0x03u, 0x04u, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(181u, 0x58u, 0x18u, TFW_ERR_UNSUPPORTED);   /* a uint */
    assert_field_refused(183u, 0x82u, 0x83u, TFW_ERR_UNSUPPORTED);   /* three members */
    assert_field_refused(184u, 0x2Fu, 0x2Eu, TFW_ERR_UNSUPPORTED);   /* -15 */
    assert_field_refused(185u, 0x58u, 0x18u, TFW_ERR_UNSUPPORTED);   /* a uint */
    assert_field_refused(186u, 0x20u, 0x1Fu, TFW_ERR_UNSUPPORTED);   /* 31 bytes */
}

static void test_an_image_size_that_is_not_an_unsigned_integer_is_refused(void)
{
    assert_field_refused(219u, 0x0Eu, 0x0Fu, TFW_ERR_UNSUPPORTED);   /* the key */
    assert_field_refused(220u, 0x18u, 0x1Bu, TFW_ERR_RANGE);         /* an 8-byte head */
    assert_field_refused(220u, 0x18u, 0x38u, TFW_ERR_UNSUPPORTED);   /* a negative int */
}

/* suit.c hold, the vendor binding: a validly signed manifest naming another
 * vendor reads, and the gate refuses it. The link uses the ATmega2560's
 * profile (mk/host.mk SUIT_TEST_CFLAGS), so the class id and board id held
 * against are the 2560's. */
static void test_a_signed_foreign_vendor_id_is_refused_by_the_gate(void)
{
    tfw_suit_manifest_t m;

    TEST_ASSERT_EQUAL_HEX8(0x50u, env[145]);
    env[146] ^= 0x01u;
    resign();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read(env, sizeof SUIT_ENVELOPE, &m));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                                sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

/* suit.c hold, the size binding's second half: the staged length agrees with
 * the manifest and the trailer's does not. */
static void test_a_size_the_trailer_disagrees_with_is_refused(void)
{
    tr.image_len = sizeof SUIT_IMAGE + 1u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                          sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

/* ---- the signed bytes (draft-ietf-suit-manifest-38 §5.2, §8.3) ----
 *
 * SUIT_ENVELOPE's Sig_structure, spelled byte for byte. The payload is the
 * CBOR encoding of the SUIT_Digest array; the one byte-string head before it
 * is the Sig_structure's own. */
static const uint8_t one_wrap[55] = {
    0x84,                                                   /* array(4) */
    0x6a, 0x53, 0x69, 0x67, 0x6e, 0x61, 0x74, 0x75, 0x72, 0x65, 0x31,  /* "Signature1" */
    0x43, 0xa1, 0x01, 0x26,                                 /* protected: {1: -7} */
    0x40,                                                   /* external_aad: h'' */
    0x58, 0x24,                                             /* payload: bstr(36) */
    0x82, 0x2f, 0x58, 0x20,                                 /* [-16, bstr(32)] */
    0xcf, 0x53, 0x7a, 0x14, 0x37, 0x58, 0xb5, 0x1f, 0x50, 0xb8, 0x05, 0x46,
    0xb7, 0x79, 0x4d, 0x97, 0x37, 0xac, 0xad, 0xd9, 0xf5, 0x83, 0x8d, 0x1c,
    0xa0, 0x6c, 0xf9, 0xa6, 0xc7, 0xc2, 0x38, 0xa5,
};

/* The same with the array wrapped once more: a payload of bstr(bstr(36)). */
static const uint8_t two_wraps[57] = {
    0x84,
    0x6a, 0x53, 0x69, 0x67, 0x6e, 0x61, 0x74, 0x75, 0x72, 0x65, 0x31,
    0x43, 0xa1, 0x01, 0x26,
    0x40,
    0x58, 0x26,                                             /* payload: bstr(38) */
    0x58, 0x24,                                             /* the additional wrapper */
    0x82, 0x2f, 0x58, 0x20,
    0xcf, 0x53, 0x7a, 0x14, 0x37, 0x58, 0xb5, 0x1f, 0x50, 0xb8, 0x05, 0x46,
    0xb7, 0x79, 0x4d, 0x97, 0x37, 0xac, 0xad, 0xd9, 0xf5, 0x83, 0x8d, 0x1c,
    0xa0, 0x6c, 0xf9, 0xa6, 0xc7, 0xc2, 0x38, 0xa5,
};

static void test_a_signature_over_the_digest_array_reads(void)
{
    tfw_suit_manifest_t m;

    sign_over(one_wrap, sizeof one_wrap);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read(env, sizeof SUIT_ENVELOPE, &m));
    TEST_ASSERT_EQUAL_UINT32(7u, m.seq);
}

static void test_the_vectors_signature_is_over_the_digest_array(void)
{
    uint8_t h[TFW_SHA256_LEN];

    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(one_wrap, sizeof one_wrap, h));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_image(h, &SUIT_ENVELOPE[SIG_OFFSET]));
}

static void test_a_signature_over_a_wrapped_digest_array_is_refused(void)
{
    sign_over(two_wraps, sizeof two_wraps);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, gate(env, sizeof SUIT_ENVELOPE, SUIT_IMAGE_DIGEST,
                                           sizeof SUIT_IMAGE));
    assert_refused_before_activation();
}

/* ---- unsupported functions (draft-ietf-suit-manifest-38 §6.1) ----
 *
 * A command, a condition or a parameter the profile lacks is refused, whether
 * the draft defines it or not, and whether soft failure is set or not. Each
 * case is a whole manifest, built here and validly signed, so the refusal is
 * the manifest reader's. Arguments and values follow the draft's CDDL, and a
 * map's keys are in order: only the item a case names gives the reader a
 * reason to refuse. */
typedef struct {
    uint8_t  b[TFW_SUIT_ENVELOPE_MAX];
    uint16_t n;
} bytes_t;

typedef struct {
    const char *what;
    uint8_t     label;      /* the bytes of b that are the label */
    uint8_t     n;
    uint8_t     b[20];      /* the label, then its argument or value */
} item_t;

/* Conditions and directives share one namespace (§6.1). */
static const item_t commands[] = {
    { "unknown command 99",             2u, 3u, { 0x18, 0x63, 0x0f } },
    { "unknown custom condition -257",  3u, 4u, { 0x39, 0x01, 0x00, 0x0f } },
    { "condition vendor-identifier",    1u, 2u, { 0x01, 0x0f } },
    { "condition class-identifier",     1u, 2u, { 0x02, 0x0f } },
    { "condition image-match",          1u, 2u, { 0x03, 0x0f } },
    { "condition component-slot",       1u, 2u, { 0x05, 0x0f } },
    { "condition check-content",        1u, 2u, { 0x06, 0x0f } },
    { "condition abort",                1u, 2u, { 0x0e, 0x0f } },
    { "condition device-identifier",    2u, 3u, { 0x18, 0x18, 0x0f } },
    { "directive set-component-index",  1u, 2u, { 0x0c, 0x00 } },
    /* [h'<soft failure, then image match>', h'<abort>', nil] */
    { "directive try-each",             1u, 15u, { 0x0f, 0x83, 0x47, 0x84, 0x14, 0xa1, 0x0d, 0xf5,
                                                   0x03, 0x0f, 0x43, 0x82, 0x0e, 0x0f, 0xf6 } },
    { "directive write",                1u, 2u, { 0x12, 0x0f } },
    { "directive fetch",                1u, 2u, { 0x15, 0x0f } },
    { "directive copy",                 1u, 2u, { 0x16, 0x0f } },
    { "directive invoke",               1u, 2u, { 0x17, 0x0f } },
    { "directive swap",                 2u, 3u, { 0x18, 0x1f, 0x0f } },
    /* h'<soft failure, then image match>' */
    { "directive run-sequence",         2u, 10u, { 0x18, 0x20, 0x47, 0x84, 0x14, 0xa1, 0x0d, 0xf5,
                                                   0x03, 0x0f } },
};

static const item_t parameters[] = {
    { "unknown parameter 99",           2u, 3u, { 0x18, 0x63, 0x00 } },
    { "unknown custom parameter -257",  3u, 4u, { 0x39, 0x01, 0x00, 0x00 } },
    { "parameter component-slot",       1u, 2u, { 0x05, 0x00 } },
    { "parameter strict-order",         1u, 2u, { 0x0c, 0xf5 } },
    { "parameter soft-failure",         1u, 2u, { 0x0d, 0xf5 } },
    { "parameter content",              1u, 2u, { 0x12, 0x40 } },
    { "parameter uri",                  1u, 4u, { 0x15, 0x62, 0x23, 0x61 } },
    { "parameter source-component",     1u, 2u, { 0x16, 0x00 } },
    { "parameter invoke-args",          1u, 2u, { 0x17, 0x40 } },
    { "parameter device-identifier",    2u, 19u, { 0x18, 0x18, 0x50 } },
    { "parameter fetch-arguments",      2u, 3u, { 0x18, 0x19, 0x40 } },
};

#define COUNT(a) ((uint8_t)(sizeof (a) / sizeof (a)[0]))

/* SUIT_MANIFEST's parameters: vendor id, class id and digest, then the size. */
#define PARAM_IDS      22u
#define PARAM_IDS_LEN  75u
#define PARAM_SIZE     97u
#define PARAM_SIZE_LEN 3u
#define SOFT_FAILURE   13u

static void put(bytes_t *o, const uint8_t *d, uint16_t n)
{
    TEST_ASSERT_TRUE((uint32_t)o->n + n <= sizeof o->b);
    memcpy(&o->b[o->n], d, n);
    o->n = (uint16_t)(o->n + n);
}

static void put1(bytes_t *o, uint8_t v)
{
    put(o, &v, 1u);
}

static void put_bstr(bytes_t *o, const bytes_t *s)
{
    TEST_ASSERT_TRUE(s->n <= 0xFFu);
    if (s->n < 24u) {
        put1(o, (uint8_t)(0x40u | s->n));
    } else {
        put1(o, 0x58u);
        put1(o, (uint8_t)s->n);
    }
    put(o, s->b, s->n);
}

/* Where a label stands in a map's key order: a negative one is last. */
static uint8_t key_of(const item_t *i)
{
    if (i->b[0] < 0x18u) { return i->b[0]; }
    return i->b[0] == 0x18u ? i->b[1] : 0xFFu;
}

/* The profile's four parameters, with soft failure set or not, and `item`,
 * when there is one, at its place in the key order. None of `parameters` comes
 * before the digest (3), and soft failure as the item is written once. */
static void put_parameters(bytes_t *o, uint8_t soft, const item_t *item)
{
    static const uint8_t soft_failure[2] = { SOFT_FAILURE, 0xf5u };   /* 13: true */
    uint8_t              members = 4u;

    if (item != NULL && key_of(item) == SOFT_FAILURE) {
        soft = 1u;
        item = NULL;
    }
    if (soft != 0u) { members++; }
    if (item != NULL) { members++; }
    put1(o, (uint8_t)(0xA0u | members));
    put(o, &SUIT_MANIFEST[PARAM_IDS], PARAM_IDS_LEN);
    if (item != NULL && key_of(item) < SOFT_FAILURE) { put(o, item->b, item->n); }
    if (soft != 0u) { put(o, soft_failure, sizeof soft_failure); }
    put(o, &SUIT_MANIFEST[PARAM_SIZE], PARAM_SIZE_LEN);
    if (item != NULL && key_of(item) > SOFT_FAILURE) { put(o, item->b, item->n); }
}

/* env: SUIT_ENVELOPE with `seq` as its shared sequence and, when there is one,
 * `extra` as a fourth manifest member under `key`; re-signed. */
static uint16_t build_env(const bytes_t *seq, uint8_t key, const bytes_t *extra)
{
    bytes_t  common = { { 0u }, 0u };
    bytes_t  man    = { { 0u }, 0u };
    bytes_t  wrap   = { { 0u }, 0u };
    uint16_t n;

    put(&common, &SUIT_MANIFEST[10], 7u);        /* {2: [[h'00']], 4: */
    put_bstr(&common, seq);
    put1(&man, extra != NULL ? 0xA4u : 0xA3u);
    put(&man, &SUIT_MANIFEST[3], 5u);            /* 1: 1, 2: 7, 3: */
    put_bstr(&man, &common);
    if (extra != NULL) {
        put1(&man, key);
        put_bstr(&man, extra);
    }
    put_bstr(&wrap, &man);

    n = (uint16_t)(122u + wrap.n);
    TEST_ASSERT_TRUE(n <= TFW_SUIT_ENVELOPE_MAX);
    memcpy(env, SUIT_ENVELOPE, 122u);
    memcpy(&env[122], wrap.b, wrap.n);
    resign_to(n);
    return n;
}

static void assert_unsupported(const char *what, uint16_t n)
{
    tfw_suit_manifest_t m;
    uint8_t             untouched[sizeof m];

    memset(&m, 0xA5, sizeof m);
    memset(untouched, 0xA5, sizeof untouched);
    TEST_ASSERT_EQUAL_MESSAGE(TFW_ERR_UNSUPPORTED, tfw_suit_read(env, n, &m), what);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(untouched, &m, sizeof m, what);
}

/* The builder itself: without an unsupported item it is the vector's
 * manifest, and it reads. */
static void test_the_built_manifest_is_the_vectors_and_reads(void)
{
    bytes_t             seq = { { 0u }, 0u };
    tfw_suit_manifest_t m;

    put1(&seq, 0x82u);
    put1(&seq, 0x14u);
    put_parameters(&seq, 0u, NULL);
    TEST_ASSERT_EQUAL_UINT16(sizeof SUIT_ENVELOPE, build_env(&seq, 0u, NULL));
    TEST_ASSERT_EQUAL_MEMORY(SUIT_MANIFEST, &env[122], sizeof SUIT_MANIFEST);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read(env, sizeof SUIT_ENVELOPE, &m));
}

static void test_an_unsupported_command_in_the_shared_sequence_is_refused(void)
{
    uint8_t i, soft;

    for (i = 0u; i < COUNT(commands); i++) {
        for (soft = 0u; soft < 2u; soft++) {
            const item_t *c     = &commands[i];
            bytes_t       after = { { 0u }, 0u };
            bytes_t       alone = { { 0u }, 0u };

            /* After override-parameters. */
            put1(&after, 0x84u);
            put1(&after, 0x14u);
            put_parameters(&after, soft, NULL);
            put(&after, c->b, c->n);
            assert_unsupported(c->what, build_env(&after, 0u, NULL));

            /* Its label in place of override-parameters', before the same map. */
            put1(&alone, 0x82u);
            put(&alone, c->b, c->label);
            put_parameters(&alone, soft, NULL);
            assert_unsupported(c->what, build_env(&alone, 0u, NULL));
        }
    }
}

/* Beside the four the profile has; then in place of the size, so that the map
 * keeps its four entries: its label before the size's value, and its label
 * with its own value. */
static void test_an_unsupported_parameter_in_the_shared_sequence_is_refused(void)
{
    uint8_t i, soft;

    for (i = 0u; i < COUNT(parameters); i++) {
        const item_t *p     = &parameters[i];
        bytes_t       label = { { 0u }, 0u };
        bytes_t       pair  = { { 0u }, 0u };

        for (soft = 0u; soft < 2u; soft++) {
            bytes_t seq = { { 0u }, 0u };

            put1(&seq, 0x82u);
            put1(&seq, 0x14u);
            put_parameters(&seq, soft, p);
            assert_unsupported(p->what, build_env(&seq, 0u, NULL));
        }

        put1(&label, 0x82u);
        put1(&label, 0x14u);
        put1(&label, 0xA4u);
        put(&label, &SUIT_MANIFEST[PARAM_IDS], PARAM_IDS_LEN);
        put(&label, p->b, p->label);
        put(&label, &SUIT_MANIFEST[PARAM_SIZE + 1u], PARAM_SIZE_LEN - 1u);
        assert_unsupported(p->what, build_env(&label, 0u, NULL));

        put1(&pair, 0x82u);
        put1(&pair, 0x14u);
        put1(&pair, 0xA4u);
        put(&pair, &SUIT_MANIFEST[PARAM_IDS], PARAM_IDS_LEN);
        put(&pair, p->b, p->n);
        assert_unsupported(p->what, build_env(&pair, 0u, NULL));
    }
}

/* The image profile has no command sequence but the shared one: a manifest
 * that carries another is refused, whatever the sequence holds: first the
 * sequence the reader accepts as the shared one, then each refused command. */
static void test_a_command_sequence_the_image_profile_lacks_is_refused(void)
{
    static const struct { uint8_t key; const char *what; } members[] = {
        { 0x07u, "suit-validate" }, { 0x08u, "suit-load" },    { 0x09u, "suit-invoke" },
        { 0x10u, "suit-payload-fetch" }, { 0x14u, "suit-install" },
    };
    static const uint8_t soft_failure[5] = { 0x84u, 0x14u, 0xa1u, 0x0du, 0xf5u };
    uint8_t              i, k, soft;
    bytes_t              shared = { { 0u }, 0u };

    put1(&shared, 0x82u);
    put1(&shared, 0x14u);
    put_parameters(&shared, 0u, NULL);

    for (k = 0u; k < COUNT(members); k++) {
        assert_unsupported(members[k].what, build_env(&shared, members[k].key, &shared));
        for (i = 0u; i < COUNT(commands); i++) {
            for (soft = 0u; soft < 2u; soft++) {
                bytes_t seq = { { 0u }, 0u };

                if (soft != 0u) {
                    put(&seq, soft_failure, sizeof soft_failure);
                } else {
                    put1(&seq, 0x82u);
                }
                put(&seq, commands[i].b, commands[i].n);
                assert_unsupported(members[k].what, build_env(&shared, members[k].key, &seq));
            }
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_signature_over_the_digest_array_reads);
    RUN_TEST(test_the_vectors_signature_is_over_the_digest_array);
    RUN_TEST(test_a_signature_over_a_wrapped_digest_array_is_refused);
    RUN_TEST(test_the_built_manifest_is_the_vectors_and_reads);
    RUN_TEST(test_an_unsupported_command_in_the_shared_sequence_is_refused);
    RUN_TEST(test_an_unsupported_parameter_in_the_shared_sequence_is_refused);
    RUN_TEST(test_a_command_sequence_the_image_profile_lacks_is_refused);
    RUN_TEST(test_the_vectors_are_what_the_signature_offset_says);
    RUN_TEST(test_a_valid_envelope_reads);
    RUN_TEST(test_a_valid_envelope_passes_the_gate_and_activates);
    RUN_TEST(test_a_flipped_signature_byte_is_refused);
    RUN_TEST(test_a_tampered_manifest_byte_is_refused);
    RUN_TEST(test_a_wrong_image_digest_is_refused);
    RUN_TEST(test_a_trailer_measurement_that_disagrees_is_refused);
    RUN_TEST(test_a_wrong_size_is_refused);
    RUN_TEST(test_a_second_block_is_refused_on_a_classical_board);
    RUN_TEST(test_a_wrong_class_id_is_refused);
    RUN_TEST(test_a_trailer_for_another_board_is_refused);
    RUN_TEST(test_a_sequence_that_is_not_the_trailers_version_is_refused);
    RUN_TEST(test_a_sequence_below_the_floor_is_refused);
    RUN_TEST(test_a_sequence_at_the_floor_passes);
    RUN_TEST(test_an_unknown_member_is_refused);
    RUN_TEST(test_a_trailing_byte_is_refused);
    RUN_TEST(test_a_truncated_envelope_is_refused);
    RUN_TEST(test_every_prefix_is_refused);
    RUN_TEST(test_an_oversized_length_is_refused);
    RUN_TEST(test_an_eight_byte_length_is_refused);
    RUN_TEST(test_an_envelope_past_the_bound_is_refused);
    RUN_TEST(test_without_the_key_nothing_verifies);
    RUN_TEST(test_a_kid_in_the_unprotected_header_reads);
    RUN_TEST(test_a_resigned_envelope_reads);
    RUN_TEST(test_a_component_id_that_is_not_an_array_is_refused);
    RUN_TEST(test_a_manifest_that_is_not_a_three_member_map_is_refused);
    RUN_TEST(test_a_manifest_version_that_is_not_one_is_refused);
    RUN_TEST(test_a_sequence_that_is_not_an_unsigned_integer_is_refused);
    RUN_TEST(test_a_common_member_that_is_not_a_bstr_is_refused);
    RUN_TEST(test_a_common_map_of_the_wrong_shape_is_refused);
    RUN_TEST(test_a_component_id_of_no_parts_or_too_many_is_refused);
    RUN_TEST(test_a_component_part_that_is_not_a_short_bstr_is_refused);
    RUN_TEST(test_a_shared_sequence_member_that_is_not_a_bstr_is_refused);
    RUN_TEST(test_a_shared_sequence_of_the_wrong_shape_is_refused);
    RUN_TEST(test_a_vendor_id_that_is_not_sixteen_bytes_is_refused);
    RUN_TEST(test_a_class_id_that_is_not_sixteen_bytes_is_refused);
    RUN_TEST(test_an_image_digest_that_is_not_sha256_is_refused);
    RUN_TEST(test_an_image_size_that_is_not_an_unsigned_integer_is_refused);
    RUN_TEST(test_a_signed_foreign_vendor_id_is_refused_by_the_gate);
    RUN_TEST(test_a_size_the_trailer_disagrees_with_is_refused);
    return UNITY_END();
}
