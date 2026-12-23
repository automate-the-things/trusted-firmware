/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The SUIT manifest subset as a public surface (docs/public-surface-stability/, row
 * #1547): golden envelopes kept as files in test/data/suit/, each named with
 * the release it was recorded at, read by the current
 * src/core/suit_integrated.c. A reader change that stops reading a recorded
 * envelope, or reads it to other fields, fails here.
 *
 * The subset's manifest is a map of exactly four keys (manifest-version,
 * sequence-number, common, install), so every golden uses every key the
 * subset accepts; the policy set and the script are its two kinds. The
 * expected fields are literals, not the vectors header, so a re-signed or
 * reshaped vector does not move them. Built with the ATmega2560's profile, as
 * test_suit_integrated is, so its policy and script class ids are held.
 *
 * The goldens were recorded from this tree at 0.4.0-alpha: the clone had no
 * release tag to record them from.
 */
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "atecc.h"
#include "atecc608a_model.h"
#include "tfw/crypto.h"
#include "tfw/boot.h"
#include "suit.h"
#include "suit_vectors.h"

#ifndef SUIT_GOLDEN_DIR
#define SUIT_GOLDEN_DIR "test/data/suit"
#endif

static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];
uint8_t *tfw_hal_handoff_block(void) { return test_handoff; }

#define BOTH ((uint8_t)(TFW_SUIT_KIND_POLICY | TFW_SUIT_KIND_SCRIPT))

static const uint8_t VENDOR[16] = { 0xf5, 0xce, 0x00, 0x48, 0x68, 0xe5, 0x5f, 0xcf,
                                    0xb7, 0x9b, 0x5b, 0x1c, 0xff, 0xbf, 0x22, 0xac };

typedef struct {
    const char    *file;
    uint8_t        kind;
    uint32_t       seq;
    uint8_t        class_id[16];
    uint8_t        digest[32];
    const uint8_t *body;
    uint32_t       body_len;
} golden_t;

static const uint8_t POLICY_BODY[22] = { 0xa5, 0x01, 0x01, 0x02, 0x81, 0x81, 0x83, 0x01,
                                         0x82, 0x03, 0x05, 0xf4, 0x03, 0xa0, 0x04, 0x19,
                                         0x03, 0xe8, 0x05, 0x19, 0x01, 0xf4 };
static const uint8_t SCRIPT_BODY[3]  = { 0x82, 0x03, 0x05 };

static const golden_t GOLDENS[] = {
    { "v0.4.0-alpha-policy.suit", TFW_SUIT_KIND_POLICY, 3u,
      { 0xd3, 0x7d, 0x83, 0xb8, 0x9b, 0xb6, 0x52, 0x35, 0x99, 0xae, 0x46, 0xe1, 0x79, 0xd5, 0x11, 0x99 },
      { 0xc0, 0xe3, 0xa1, 0x14, 0x45, 0x9d, 0xde, 0x65, 0x0b, 0xdf, 0x20, 0xae, 0x83, 0x4c, 0xa8, 0x1b,
        0x53, 0x5a, 0x4a, 0xcb, 0x4a, 0x99, 0x5f, 0xb5, 0x53, 0xfb, 0xc1, 0x00, 0x53, 0xf3, 0x73, 0x8e },
      POLICY_BODY, sizeof POLICY_BODY },
    { "v0.4.0-alpha-script.suit", TFW_SUIT_KIND_SCRIPT, 1u,
      { 0xbe, 0x16, 0x7f, 0xb7, 0x9e, 0x99, 0x50, 0x0c, 0x91, 0x88, 0x29, 0x3b, 0xce, 0x9c, 0x09, 0x5d },
      { 0x2c, 0x23, 0x7d, 0xcb, 0xbc, 0xb0, 0x16, 0xee, 0xb3, 0xba, 0x76, 0x6e, 0x99, 0xce, 0x0a, 0x2d,
        0x8d, 0x1d, 0xbb, 0x70, 0xac, 0xd6, 0x23, 0x5f, 0x4b, 0xe2, 0xb0, 0x16, 0x11, 0x98, 0x10, 0x2c },
      SCRIPT_BODY, sizeof SCRIPT_BODY },
};
#define GOLDEN_COUNT (sizeof GOLDENS / sizeof GOLDENS[0])

static uint8_t env[TFW_SUIT_INTEGRATED_MAX + 1u];

void setUp(void)
{
    tfw_model_reset();
    memset(test_handoff, 0, sizeof test_handoff);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, SUIT_PUB);
}

void tearDown(void) {}

static uint16_t load(const golden_t *g)
{
    char   path[256];
    FILE  *f;
    size_t n;

    snprintf(path, sizeof path, "%s/%s", SUIT_GOLDEN_DIR, g->file);
    f = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(f, path);
    n = fread(env, 1u, sizeof env, f);
    fclose(f);
    TEST_ASSERT_TRUE_MESSAGE(n > 0u && n <= TFW_SUIT_INTEGRATED_MAX, path);
    return (uint16_t)n;
}

static void test_every_golden_reads_to_its_stated_fields(void)
{
    for (size_t i = 0; i < GOLDEN_COUNT; i++) {
        const golden_t     *g = &GOLDENS[i];
        tfw_suit_manifest_t m;
        const uint8_t      *payload = 0;
        uint8_t             kind    = 0u;
        uint16_t            n       = load(g);

        TEST_ASSERT_EQUAL_MESSAGE(TFW_OK,
                                  tfw_suit_read_integrated(env, n, SUIT_TENANT_PUB, BOTH, &m,
                                                           &payload, &kind),
                                  g->file);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(g->kind, kind, g->file);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(g->seq, m.seq, g->file);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(g->body_len, m.image_size, g->file);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(VENDOR, m.vendor, sizeof VENDOR, g->file);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g->class_id, m.class_id, sizeof g->class_id, g->file);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g->digest, m.image_digest, sizeof g->digest, g->file);
        TEST_ASSERT_EQUAL_PTR_MESSAGE(&env[n - g->body_len], payload, g->file);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g->body, payload, g->body_len, g->file);
    }
}

/* Every byte of a golden is held: the signature covers the manifest, the
 * manifest's digest covers the payload, and the structure the rest. One
 * changed byte anywhere is refused. */
static void test_one_changed_byte_in_any_golden_is_refused(void)
{
    for (size_t i = 0; i < GOLDEN_COUNT; i++) {
        uint16_t n = load(&GOLDENS[i]);

        for (uint16_t at = 0u; at < n; at++) {
            tfw_suit_manifest_t m;
            const uint8_t      *payload = 0;
            uint8_t             kind    = 0u;

            env[at] ^= 0x01u;
            if (tfw_suit_read_integrated(env, n, SUIT_TENANT_PUB, BOTH, &m, &payload, &kind)
                == TFW_OK) {
                char msg[96];
                snprintf(msg, sizeof msg, "%s: byte %u changed and still read",
                         GOLDENS[i].file, (unsigned)at);
                TEST_FAIL_MESSAGE(msg);
            }
            env[at] ^= 0x01u;
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_golden_reads_to_its_stated_fields);
    RUN_TEST(test_one_changed_byte_in_any_golden_is_refused);
    return UNITY_END();
}
