/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The install gate of a board with no tfw-boot (src/core/ota_gate_trailer.c,
 * #1692), with the real trailer parser, SUIT gate and P-256 verify.
 *
 * The oracle is the gate's contract: TFW_OK only for a trailer v1 and a SUIT
 * envelope that both hold for the staged image and are both signed under the
 * image key, and otherwise tfw_suit_gate's own status, or TFW_ERR_CRYPTO for
 * the trailer's signature. Both are signed here with a derived key, through the
 * build's emitter, so every refusal is one field away from a pass.
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "tfw/boot.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "boot_image.h"
#include "ota_gate_trailer.h"
#include "suit.h"
#include "sha256.h"
#include "uECC.h"
#include "emit.h"

#define SEQ       7u
#define IMAGE_LEN 64u

static const uint8_t VENDOR[TFW_SUIT_ID_LEN] = TFW_SUIT_VENDOR_ID;
static const uint8_t CLASS[TFW_SUIT_ID_LEN]  = TFW_SUIT_CLASS_ID;

static uint8_t  priv[32];
static uint8_t  pub[64];
static uint32_t seed;

/* The provider: the project's SHA-256, and the image key's verify through the
 * soft tier's P-256. */
tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

tfw_status_t tfw_crypto_verify_image(const uint8_t digest[32], const uint8_t sig[64])
{
    return tfw_crypto_verify_operator(digest, sig, pub);
}

static int ecdsa_rng(uint8_t *d, unsigned n)
{
    for (unsigned i = 0u; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        d[i] = (uint8_t)(seed >> 16);
    }
    return 1;
}

static void sign(const uint8_t *p, uint16_t len, uint8_t sig[64])
{
    uint8_t h[32];

    tfw_sha256(p, len, h);
    TEST_ASSERT_EQUAL_INT(1, uECC_sign(priv, h, 32u, sig, uECC_secp256r1()));
}

/* The staged image as the caller measured it, and what the manifest and the
 * trailer say of it. */
static uint8_t             staged_digest[32];
static uint32_t            staged_len;
static tfw_suit_manifest_t man;
static tfw_boot_trailer_t  trailer;
static tfw_boot_platform_t plat;
static uint8_t             raw[TFW_BOOT_TRAILER_LEN];
/* One byte more than an envelope may have. */
static uint8_t             env[TFW_SUIT_ENVELOPE_MAX + 1u];
static uint16_t            env_len;

/* Everything holds, and nothing is signed yet. */
static void describe(void)
{
    uint8_t image[IMAGE_LEN];

    for (uint8_t i = 0u; i < sizeof image; i++) {
        image[i] = (uint8_t)(0x33u ^ i);
    }
    tfw_sha256(image, (uint16_t)sizeof image, staged_digest);
    staged_len = sizeof image;

    memcpy(man.vendor, VENDOR, sizeof man.vendor);
    memcpy(man.class_id, CLASS, sizeof man.class_id);
    memcpy(man.image_digest, staged_digest, sizeof man.image_digest);
    man.image_size = sizeof image;
    man.seq        = SEQ;

    memset(&trailer, 0, sizeof trailer);
    trailer.board_id      = (uint8_t)TFW_BOARD_ID;
    trailer.image_version = SEQ;
    trailer.image_len     = sizeof image;
    memcpy(trailer.measurement, staged_digest, sizeof trailer.measurement);

    memset(&plat, 0, sizeof plat);
    plat.ota_state = TFW_BOOT_OTA_RECEIVING;
}

/* The envelope and the trailer, each signed as it now stands. */
static void seal(void)
{
    uint8_t m[160];
    uint8_t tbs[192];
    uint8_t sig[64];
    size_t  mn = tfw_suit_emit_manifest(m, sizeof m, man.image_digest, man.image_size,
                                        man.seq, man.vendor, man.class_id);
    size_t  tn = tfw_suit_emit_tbs(tbs, sizeof tbs, m, mn);

    TEST_ASSERT_NOT_EQUAL(0u, mn);
    TEST_ASSERT_NOT_EQUAL(0u, tn);
    sign(tbs, (uint16_t)tn, sig);
    env_len = (uint16_t)tfw_suit_emit_envelope(env, sizeof env, m, mn, sig);
    TEST_ASSERT_NOT_EQUAL(0u, env_len);

    tfw_boot_trailer_serialise(&trailer, raw);
    sign(raw, (uint16_t)TFW_BOOT_TR_SIGNED_LEN, trailer.signature);
    tfw_boot_trailer_serialise(&trailer, raw);
}

void setUp(void)
{
    seed = 0x1692u;
    for (uint8_t i = 0u; i < sizeof priv; i++) {
        priv[i] = (uint8_t)(0x21u + i);
    }
    uECC_set_rng(ecdsa_rng);
    TEST_ASSERT_EQUAL_INT(1, uECC_compute_public_key(priv, pub, uECC_secp256r1()));
    describe();
    seal();
}

void tearDown(void) {}

static tfw_status_t gate(void)
{
    return tfw_ota_gate_trailer(&plat, raw, staged_digest, staged_len, env, env_len);
}

/* Refused with st, by a gate that passed the same image before the change. */
static void assert_refused(tfw_status_t st)
{
    plat.ota_state = TFW_BOOT_OTA_RECEIVING;
    TEST_ASSERT_EQUAL_HEX8(st, gate());
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_FAILED, plat.ota_state);
}

static void test_passes_a_signed_trailer_and_manifest(void)
{
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, gate());
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_VERIFIED, plat.ota_state);

    plat.rollback_floor = SEQ;
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, gate());
}

static void test_refuses_a_bad_trailer_signature(void)
{
    /* Each half of the signature, and each field it covers that no other check
     * reads: the manifest holds in all of them. */
    static const uint8_t at[] = { TFW_BOOT_TR_SIGNATURE, TFW_BOOT_TR_SIGNATURE + 63u,
                                  TFW_BOOT_TR_IMAGE_FLAGS };

    for (size_t i = 0u; i < sizeof at; i++) {
        raw[at[i]] ^= 0x01u;
        assert_refused(TFW_ERR_CRYPTO);
        raw[at[i]] ^= 0x01u;
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, gate());
    }

    /* Signed under another key. */
    priv[0] ^= 0x01u;
    sign(raw, (uint16_t)TFW_BOOT_TR_SIGNED_LEN, &raw[TFW_BOOT_TR_SIGNATURE]);
    assert_refused(TFW_ERR_CRYPTO);
}

static void test_refuses_what_is_not_a_trailer_v1(void)
{
    raw[TFW_BOOT_TR_VERSION] = 2u;
    assert_refused(TFW_ERR_UNSUPPORTED);
    /* Before the envelope is read: this one alone is refused with RANGE. */
    env_len--;
    assert_refused(TFW_ERR_UNSUPPORTED);
}

/* One fact changed in what the manifest, the trailer or the caller says; the
 * signatures are made after it, so they hold. */
static void other_vendor(void)      { man.vendor[0] ^= 0x01u; }
static void other_class(void)       { man.class_id[0] ^= 0x01u; }
static void other_board(void)       { trailer.board_id = (uint8_t)(TFW_BOARD_ID + 1u); }
static void digest_not_staged(void) { staged_digest[0] ^= 0x01u; }
static void digest_not_trailer(void) { trailer.measurement[0] ^= 0x01u; }
static void size_not_staged(void)   { staged_len--; }
static void size_not_trailer(void)  { trailer.image_len--; }
static void seq_not_version(void)   { man.seq++; }
static void seq_below_floor(void)   { plat.rollback_floor = SEQ + 1u; }

/* One change to the envelope's bytes, after its signature. */
static void envelope_too_long(void) { env_len = TFW_SUIT_ENVELOPE_MAX + 1u; }
static void envelope_cut(void)      { env_len--; }
static void envelope_none(void)     { env[0] = 0xFFu; }
static void manifest_changed(void)  { env[env_len - 1u] ^= 0x01u; }

static void test_refuses_each_manifest_refusal_of_tfw_suit_gate(void)
{
    static const struct {
        void       (*before)(void);
        void       (*after)(void);
        tfw_status_t want;
    } refusal[] = {
        { NULL,               envelope_too_long, TFW_ERR_RANGE },
        { NULL,               envelope_cut,      TFW_ERR_RANGE },
        { NULL,               envelope_none,     TFW_ERR_UNSUPPORTED },
        { NULL,               manifest_changed,  TFW_ERR_CRYPTO },
        { other_vendor,       NULL,              TFW_ERR_UNSUPPORTED },
        { other_class,        NULL,              TFW_ERR_UNSUPPORTED },
        { other_board,        NULL,              TFW_ERR_UNSUPPORTED },
        { digest_not_staged,  NULL,              TFW_ERR_CRYPTO },
        { digest_not_trailer, NULL,              TFW_ERR_CRYPTO },
        { size_not_staged,    NULL,              TFW_ERR_RANGE },
        { size_not_trailer,   NULL,              TFW_ERR_RANGE },
        { seq_not_version,    NULL,              TFW_ERR_PROTECTED_REGION },
        { seq_below_floor,    NULL,              TFW_ERR_PROTECTED_REGION },
    };

    for (size_t i = 0u; i < sizeof refusal / sizeof refusal[0]; i++) {
        describe();
        if (refusal[i].before != NULL) {
            refusal[i].before();
        }
        seal();
        if (refusal[i].after != NULL) {
            refusal[i].after();
        }
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(refusal[i].want, gate(), "the refusal's status");
        TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_FAILED, plat.ota_state);
    }
}

/* The envelope signed under another key: tfw_suit_gate's own signature check,
 * with a trailer that would pass. */
static void test_refuses_an_envelope_of_another_key(void)
{
    uint8_t good[TFW_BOOT_TRAILER_LEN];

    memcpy(good, raw, sizeof good);
    priv[0] ^= 0x01u;
    seal();
    memcpy(raw, good, sizeof good);
    assert_refused(TFW_ERR_CRYPTO);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_passes_a_signed_trailer_and_manifest);
    RUN_TEST(test_refuses_a_bad_trailer_signature);
    RUN_TEST(test_refuses_what_is_not_a_trailer_v1);
    RUN_TEST(test_refuses_each_manifest_refusal_of_tfw_suit_gate);
    RUN_TEST(test_refuses_an_envelope_of_another_key);
    return UNITY_END();
}
