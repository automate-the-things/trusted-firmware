/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The i.MX 95 M7's install-time OTA gate (#1440 slice 11): trailer v1 with
 * board id 0x41, the SUIT binding, digest, size and the software floor, then
 * the trailer's signature under the image key, all before OTA_ACTIVATE.
 *
 * Built with the frdm-imx95-m7 profile (board id 0x41 and its SUIT class id),
 * against the software element holding a test key in the image-signing slot.
 * The envelope and the trailer are both signed here with that key, through
 * the build's emitter, so every refusal is a single field away from a pass.
 */
#include <string.h>
#include "unity.h"
#include "atecc.h"
#include "atecc608a_model.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/boot.h"
#include "suit.h"
#include "sha256.h"
#include "uECC.h"
#include "emit.h"
#include "ota_gate_imx95.h"

static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];
uint8_t *tfw_hal_handoff_block(void) { return test_handoff; }

#define SEQ 7u

static const uint8_t VENDOR[16] = TFW_SUIT_VENDOR_ID;
static const uint8_t CLASS[16]  = TFW_SUIT_CLASS_ID;

static tfw_boot_platform_t plat;
static uint8_t             priv[32];
static uint8_t             image[64];
static uint8_t             digest[32];
static uint8_t             raw[TFW_BOOT_TRAILER_LEN];
static uint8_t             env[TFW_SUIT_ENVELOPE_MAX];
static uint16_t            env_len;
static uint32_t            seed;

static int ecdsa_rng(uint8_t *d, unsigned n)
{
    for (unsigned i = 0u; i < n; i++) {
        seed  = seed * 1103515245u + 12345u;
        d[i] = (uint8_t)(seed >> 16);
    }
    return 1;
}

static void sign_hash(const uint8_t h[32], uint8_t sig[64])
{
    uECC_set_rng(ecdsa_rng);
    TEST_ASSERT_EQUAL_INT(1, uECC_sign(priv, h, 32u, sig, uECC_secp256r1()));
}

/* A signed envelope for the staged image under the given class id and
 * sequence number. */
static void make_env(const uint8_t class_id[16], uint32_t seq)
{
    uint8_t man[160];
    uint8_t tbs[192];
    uint8_t h[32];
    uint8_t sig[64];
    size_t  mn = tfw_suit_emit_manifest(man, sizeof man, digest, sizeof image, seq,
                                        VENDOR, class_id);
    size_t  tn = tfw_suit_emit_tbs(tbs, sizeof tbs, man, mn);
    size_t  n;

    TEST_ASSERT_NOT_EQUAL(0u, mn);
    TEST_ASSERT_NOT_EQUAL(0u, tn);
    tfw_sha256(tbs, (uint16_t)tn, h);
    sign_hash(h, sig);
    n = tfw_suit_emit_envelope(env, sizeof env, man, mn, sig);
    TEST_ASSERT_NOT_EQUAL(0u, n);
    env_len = (uint16_t)n;
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* A trailer v1 for the staged image naming board_id, signed over its span. */
static void make_trailer(uint8_t board_id)
{
    uint8_t h[32];

    memset(raw, 0, sizeof raw);
    put_u32(&raw[TFW_BOOT_TR_MAGIC], TFW_BOOT_TRAILER_MAGIC);
    raw[TFW_BOOT_TR_VERSION]     = (uint8_t)TFW_BOOT_TRAILER_VERSION;
    raw[TFW_BOOT_TR_VERSION + 1] = 0u;
    raw[TFW_BOOT_TR_BOARD_ID]    = board_id;
    put_u32(&raw[TFW_BOOT_TR_IMAGE_VERSION], SEQ);
    put_u32(&raw[TFW_BOOT_TR_IMAGE_LEN], sizeof image);
    memcpy(&raw[TFW_BOOT_TR_MEASUREMENT], digest, sizeof digest);
    tfw_sha256(raw, (uint16_t)TFW_BOOT_TR_SIGNED_LEN, h);
    sign_hash(h, &raw[TFW_BOOT_TR_SIGNATURE]);
}

void setUp(void)
{
    uint8_t pub[64];

    tfw_model_reset();
    memset(test_handoff, 0, sizeof test_handoff);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());

    seed = 0x1440u;
    for (uint8_t i = 0u; i < sizeof priv; i++) {
        priv[i] = (uint8_t)(0x21u + i);
    }
    TEST_ASSERT_EQUAL_INT(1, uECC_compute_public_key(priv, pub, uECC_secp256r1()));
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, pub);

    for (uint8_t i = 0u; i < sizeof image; i++) {
        image[i] = (uint8_t)(0x95u ^ i);
    }
    tfw_sha256(image, (uint16_t)sizeof image, digest);

    memset(&plat, 0, sizeof plat);
    plat.ota_state  = TFW_BOOT_OTA_RECEIVING;
    plat.boot_state = TFW_BOOT_STATE_GOOD;

    make_env(CLASS, SEQ);
    make_trailer((uint8_t)TFW_IMX95_OTA_BOARD_ID);
}

void tearDown(void) {}

static tfw_status_t gate(void)
{
    return tfw_imx95_ota_gate(&plat, raw, digest, sizeof image, env, env_len);
}

static void assert_refused(tfw_status_t want)
{
    TEST_ASSERT_EQUAL(want, gate());
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_FAILED, plat.ota_state);
}

static void test_the_build_is_the_imx95_profile(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x41u, TFW_BOARD_ID);
    TEST_ASSERT_EQUAL_HEX8(TFW_BOARD_ID, TFW_IMX95_OTA_BOARD_ID);
}

static void test_a_signed_trailer_and_envelope_pass(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, gate());
    TEST_ASSERT_EQUAL_UINT8(TFW_BOOT_OTA_VERIFIED, plat.ota_state);
}

static void test_a_trailer_for_another_board_is_refused(void)
{
    make_trailer(0x02u);
    assert_refused(TFW_ERR_UNSUPPORTED);
}

static void test_another_boards_class_id_is_refused(void)
{
    static const uint8_t other[16] = { 0xdcu, 0x97u, 0xb9u, 0xd0u, 0x38u, 0xd6u, 0x58u, 0xe0u,
                                       0xbbu, 0x18u, 0x98u, 0xbbu, 0x24u, 0x14u, 0xd1u, 0x31u };

    make_env(other, SEQ);
    assert_refused(TFW_ERR_UNSUPPORTED);
}

static void test_a_sequence_below_the_floor_is_refused(void)
{
    plat.rollback_floor = SEQ + 1u;
    assert_refused(TFW_ERR_PROTECTED_REGION);
}

static void test_a_sequence_at_the_floor_passes(void)
{
    plat.rollback_floor = SEQ;
    TEST_ASSERT_EQUAL(TFW_OK, gate());
}

static void test_a_tampered_envelope_is_refused(void)
{
    env[env_len - 1u] ^= 0x01u;
    assert_refused(TFW_ERR_CRYPTO);
}

static void test_a_staged_image_that_is_not_the_manifests_is_refused(void)
{
    digest[0] ^= 0x01u;
    assert_refused(TFW_ERR_CRYPTO);
}

static void test_a_bad_trailer_signature_is_refused(void)
{
    raw[TFW_BOOT_TR_SIGNATURE] ^= 0x01u;
    assert_refused(TFW_ERR_CRYPTO);
}

static void test_a_trailer_field_changed_after_signing_is_refused(void)
{
    raw[TFW_BOOT_TR_IMAGE_FLAGS] ^= 0x01u;
    assert_refused(TFW_ERR_CRYPTO);
}

static void test_a_trailer_of_another_version_is_refused(void)
{
    raw[TFW_BOOT_TR_VERSION] = 2u;
    assert_refused(TFW_ERR_UNSUPPORTED);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_build_is_the_imx95_profile);
    RUN_TEST(test_a_signed_trailer_and_envelope_pass);
    RUN_TEST(test_a_trailer_for_another_board_is_refused);
    RUN_TEST(test_another_boards_class_id_is_refused);
    RUN_TEST(test_a_sequence_below_the_floor_is_refused);
    RUN_TEST(test_a_sequence_at_the_floor_passes);
    RUN_TEST(test_a_tampered_envelope_is_refused);
    RUN_TEST(test_a_staged_image_that_is_not_the_manifests_is_refused);
    RUN_TEST(test_a_bad_trailer_signature_is_refused);
    RUN_TEST(test_a_trailer_field_changed_after_signing_is_refused);
    RUN_TEST(test_a_trailer_of_another_version_is_refused);
    return UNITY_END();
}
