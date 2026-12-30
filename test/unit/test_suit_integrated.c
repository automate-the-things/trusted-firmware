/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The integrated-payload SUIT reader (src/core/suit_integrated.c), one case per
 * row of docs/hsm-self-defence/adr-response-policy-format.md D7, against the
 * literals in testdata/suit_vectors.h. The caller's key goes through the
 * element tier's tfw_crypto_verify_operator on the software element, so every
 * signature is checked by real ECDSA. The board's own key sits in the
 * image-signing slot, as on a board, to show it buys nothing here. Built with
 * the ATmega2560's profile, so its policy and script class ids (D2) are the
 * ones held.
 */
#include <string.h>
#include "unity.h"
#include "atecc.h"
#include "atecc608a_model.h"
#include "tfw/crypto.h"
#include "tfw/boot.h"
#include "suit.h"
#include "suit_vectors.h"

static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];
uint8_t *tfw_hal_handoff_block(void) { return test_handoff; }

static uint8_t env[sizeof SUIT_POLICY_ENVELOPE];
static uint8_t kind;

#define BOTH  ((uint8_t)(TFW_SUIT_KIND_POLICY | TFW_SUIT_KIND_SCRIPT))
#define UNSET 0xEEu

/* Where things sit in SUIT_POLICY_ENVELOPE: the signature at the same offset
 * as SUIT_ENVELOPE's (the auth wrapper is the same shape), the manifest's
 * sequence number, then the payload's
 * tstr key "#policy" and its bstr, the last 22 bytes. */
#define SIG_OFFSET   57u
#define MANIFEST_SEQ 128u
#define NAME_OFFSET  239u
#define BODY_HEAD    247u
#define BODY_OFFSET  248u

void setUp(void)
{
    tfw_model_reset();
    memset(test_handoff, 0, sizeof test_handoff);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, SUIT_PUB);
    memcpy(env, SUIT_POLICY_ENVELOPE, sizeof env);
    kind = UNSET;
}

void tearDown(void) {}

static tfw_status_t read_env(uint16_t n, const uint8_t key[TFW_SUIT_KEY_LEN],
                             tfw_suit_manifest_t *m, const uint8_t **payload)
{
    return tfw_suit_read_integrated(env, n, key, BOTH, m, payload, &kind);
}

static void test_the_vectors_are_where_the_offsets_say(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x58u, SUIT_POLICY_ENVELOPE[SIG_OFFSET - 2u]);
    TEST_ASSERT_EQUAL_HEX8(0x40u, SUIT_POLICY_ENVELOPE[SIG_OFFSET - 1u]);
    TEST_ASSERT_EQUAL_HEX8(0x67u, SUIT_POLICY_ENVELOPE[NAME_OFFSET]);
    TEST_ASSERT_EQUAL_MEMORY("#policy", &SUIT_POLICY_ENVELOPE[NAME_OFFSET + 1u], 7u);
    TEST_ASSERT_EQUAL_HEX8(0x56u, SUIT_POLICY_ENVELOPE[BODY_HEAD]);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_POLICY_BODY, &SUIT_POLICY_ENVELOPE[BODY_OFFSET],
                             sizeof SUIT_POLICY_BODY);
    TEST_ASSERT_EQUAL_UINT(sizeof SUIT_POLICY_ENVELOPE, BODY_OFFSET + sizeof SUIT_POLICY_BODY);
}

/* D7: a good envelope under its key. */
static void test_a_good_envelope_under_its_key_is_read(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    TEST_ASSERT_EQUAL(TFW_OK, read_env(sizeof env, SUIT_TENANT_PUB, &m, &payload));
    TEST_ASSERT_EQUAL_UINT32(3u, m.seq);
    TEST_ASSERT_EQUAL_UINT32(sizeof SUIT_POLICY_BODY, m.image_size);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_POLICY_DIGEST, m.image_digest, sizeof SUIT_POLICY_DIGEST);
    TEST_ASSERT_EQUAL_PTR(&env[BODY_OFFSET], payload);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_POLICY_BODY, payload, sizeof SUIT_POLICY_BODY);
}

/* D7: the board key is refused for a policy envelope. */
static void test_the_board_key_is_refused_for_a_policy_envelope(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, read_env(sizeof env, SUIT_PUB, &m, &payload));
    TEST_ASSERT_NULL(payload);
}

/* And the other way: the image reader, which checks the board key, refuses
 * the policy envelope, and the policy key does not verify an image. */
static void test_the_image_reader_refuses_a_policy_envelope(void)
{
    tfw_suit_manifest_t m;

    TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_suit_read(SUIT_POLICY_ENVELOPE_DETACHED,
                                                sizeof SUIT_POLICY_ENVELOPE_DETACHED, &m));
    TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_suit_read(SUIT_POLICY_ENVELOPE,
                                                sizeof SUIT_POLICY_ENVELOPE, &m));
}

static void test_the_policy_key_does_not_verify_an_image(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_suit_read_integrated(SUIT_ENVELOPE, sizeof SUIT_ENVELOPE,
                                                               SUIT_TENANT_PUB, BOTH, &m, &payload,
                                                               &kind));
    TEST_ASSERT_NULL(payload);
}

static void test_a_flipped_signature_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    env[SIG_OFFSET + 5u] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, read_env(sizeof env, SUIT_TENANT_PUB, &m, &payload));
    TEST_ASSERT_NULL(payload);
}

/* A byte of the manifest (its sequence number) no longer matches the digest
 * the signature covers. */
static void test_a_flipped_manifest_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    TEST_ASSERT_EQUAL_HEX8(0x03u, env[MANIFEST_SEQ]);
    env[MANIFEST_SEQ] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, read_env(sizeof env, SUIT_TENANT_PUB, &m, &payload));
    TEST_ASSERT_NULL(payload);
}

/* D7: a payload digest mismatch. The payload is outside the signed bytes, so
 * the signature holds and the digest is what refuses it. */
static void test_a_payload_digest_mismatch_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    env[BODY_OFFSET + 10u] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, read_env(sizeof env, SUIT_TENANT_PUB, &m, &payload));
    TEST_ASSERT_NULL(payload);
}

/* D7: a detached payload where integrated is required. */
static void test_a_detached_payload_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
                      tfw_suit_read_integrated(SUIT_POLICY_ENVELOPE_DETACHED,
                                               sizeof SUIT_POLICY_ENVELOPE_DETACHED,
                                               SUIT_TENANT_PUB, BOTH, &m, &payload, &kind));
    TEST_ASSERT_NULL(payload);
}

static void test_a_payload_under_another_name_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    env[NAME_OFFSET + 2u] = (uint8_t)'q';
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, read_env(sizeof env, SUIT_TENANT_PUB, &m, &payload));
    TEST_ASSERT_NULL(payload);
}

static void test_a_payload_of_the_wrong_size_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    env[BODY_HEAD] = 0x55u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, read_env(sizeof env - 1u, SUIT_TENANT_PUB, &m, &payload));
    TEST_ASSERT_NULL(payload);
}

/* D7: truncation, at every length short of the whole. */
static void test_every_truncation_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;
    uint16_t            n;

    for (n = 0u; n < sizeof env; n++) {
        TEST_ASSERT_EQUAL(TFW_ERR_RANGE, read_env(n, SUIT_TENANT_PUB, &m, &payload));
    }
    TEST_ASSERT_NULL(payload);
}

static void test_trailing_bytes_are_refused(void)
{
    static uint8_t      longer[sizeof SUIT_POLICY_ENVELOPE + 1u];
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    memcpy(longer, SUIT_POLICY_ENVELOPE, sizeof SUIT_POLICY_ENVELOPE);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, tfw_suit_read_integrated(longer, sizeof longer, SUIT_TENANT_PUB,
                                                           BOTH, &m, &payload, &kind));
    TEST_ASSERT_NULL(payload);
}

static void test_an_envelope_past_the_bound_is_refused(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    TEST_ASSERT_EQUAL(TFW_ERR_RANGE,
                      tfw_suit_read_integrated(env, (uint16_t)(TFW_SUIT_INTEGRATED_MAX + 1u),
                                               SUIT_TENANT_PUB, BOTH, &m, &payload, &kind));
    TEST_ASSERT_NULL(payload);
}

/* Slice 2: the class ids of ADR D2 and the kind they claim. Each refusal
 * leaves the manifest, the payload pointer and the kind as they were. */
static void refused(tfw_status_t want, const uint8_t *e, uint16_t n, uint8_t expect)
{
    tfw_suit_manifest_t m;
    tfw_suit_manifest_t before;
    const uint8_t      *payload = 0;
    uint8_t             k       = UNSET;

    memset(&m, 0xA5, sizeof m);
    memset(&before, 0xA5, sizeof before);
    TEST_ASSERT_EQUAL(want, tfw_suit_read_integrated(e, n, SUIT_TENANT_PUB, expect, &m, &payload, &k));
    TEST_ASSERT_NULL(payload);
    TEST_ASSERT_EQUAL_HEX8(UNSET, k);
    TEST_ASSERT_EQUAL_MEMORY(&before, &m, sizeof m);
}

static void test_a_policy_set_is_read_as_a_policy_set(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    TEST_ASSERT_EQUAL(TFW_OK, read_env(sizeof env, SUIT_TENANT_PUB, &m, &payload));
    TEST_ASSERT_EQUAL_HEX8(TFW_SUIT_KIND_POLICY, kind);
    kind = UNSET;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read_integrated(env, sizeof env, SUIT_TENANT_PUB,
                                                       TFW_SUIT_KIND_POLICY, &m, &payload, &kind));
    TEST_ASSERT_EQUAL_HEX8(TFW_SUIT_KIND_POLICY, kind);
}

static void test_a_script_is_read_as_a_script(void)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;
    const uint16_t      at      = sizeof SUIT_SCRIPT_ENVELOPE - sizeof SUIT_SCRIPT_BODY;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read_integrated(SUIT_SCRIPT_ENVELOPE,
                                                       sizeof SUIT_SCRIPT_ENVELOPE, SUIT_TENANT_PUB,
                                                       BOTH, &m, &payload, &kind));
    TEST_ASSERT_EQUAL_HEX8(TFW_SUIT_KIND_SCRIPT, kind);
    TEST_ASSERT_EQUAL_UINT32(1u, m.seq);
    TEST_ASSERT_EQUAL_UINT32(sizeof SUIT_SCRIPT_BODY, m.image_size);
    TEST_ASSERT_EQUAL_PTR(&SUIT_SCRIPT_ENVELOPE[at], payload);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_SCRIPT_BODY, payload, sizeof SUIT_SCRIPT_BODY);
    kind = UNSET;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read_integrated(SUIT_SCRIPT_ENVELOPE,
                                                       sizeof SUIT_SCRIPT_ENVELOPE, SUIT_TENANT_PUB,
                                                       TFW_SUIT_KIND_SCRIPT, &m, &payload, &kind));
    TEST_ASSERT_EQUAL_HEX8(TFW_SUIT_KIND_SCRIPT, kind);
}

/* D2: the verifier is told which class it expects. */
static void test_a_kind_the_caller_does_not_expect_is_refused(void)
{
    refused(TFW_ERR_UNSUPPORTED, SUIT_POLICY_ENVELOPE, sizeof SUIT_POLICY_ENVELOPE,
            TFW_SUIT_KIND_SCRIPT);
    refused(TFW_ERR_UNSUPPORTED, SUIT_SCRIPT_ENVELOPE, sizeof SUIT_SCRIPT_ENVELOPE,
            TFW_SUIT_KIND_POLICY);
    refused(TFW_ERR_UNSUPPORTED, SUIT_POLICY_ENVELOPE, sizeof SUIT_POLICY_ENVELOPE, 0u);
    refused(TFW_ERR_UNSUPPORTED, SUIT_SCRIPT_ENVELOPE, sizeof SUIT_SCRIPT_ENVELOPE, 0u);
}

/* D7 step 4: a class not this board's policy or script class, each validly
 * signed under the caller's key. */
static void test_the_image_class_is_refused(void)
{
    refused(TFW_ERR_UNSUPPORTED, SUIT_POLICY_ENVELOPE_CLASS_IMAGE,
            sizeof SUIT_POLICY_ENVELOPE_CLASS_IMAGE, BOTH);
}

static void test_another_boards_policy_class_is_refused(void)
{
    refused(TFW_ERR_UNSUPPORTED, SUIT_POLICY_ENVELOPE_CLASS_328P,
            sizeof SUIT_POLICY_ENVELOPE_CLASS_328P, BOTH);
}

static void test_a_class_of_all_zero_is_refused(void)
{
    refused(TFW_ERR_UNSUPPORTED, SUIT_POLICY_ENVELOPE_CLASS_ZERO,
            sizeof SUIT_POLICY_ENVELOPE_CLASS_ZERO, BOTH);
}

static void test_another_vendor_is_refused(void)
{
    refused(TFW_ERR_UNSUPPORTED, SUIT_POLICY_ENVELOPE_VENDOR, sizeof SUIT_POLICY_ENVELOPE_VENDOR,
            BOTH);
}

/* Step 4 runs before the payload's: another class with a bad payload is the
 * class's refusal, not the digest's. */
static void test_the_class_is_held_before_the_payload(void)
{
    static uint8_t e[sizeof SUIT_POLICY_ENVELOPE_CLASS_IMAGE];

    memcpy(e, SUIT_POLICY_ENVELOPE_CLASS_IMAGE, sizeof e);
    e[sizeof e - 1u] ^= 0x01u;
    refused(TFW_ERR_UNSUPPORTED, e, sizeof e, BOTH);
}

/* An envelope that claims one kind and carries the other. */
static void test_a_policy_class_carrying_a_script_is_refused(void)
{
    refused(TFW_ERR_UNSUPPORTED, SUIT_POLICY_ENVELOPE_CARRIES_SCRIPT,
            sizeof SUIT_POLICY_ENVELOPE_CARRIES_SCRIPT, BOTH);
}

static void test_a_script_class_carrying_a_policy_set_is_refused(void)
{
    refused(TFW_ERR_UNSUPPORTED, SUIT_SCRIPT_ENVELOPE_CARRIES_POLICY,
            sizeof SUIT_SCRIPT_ENVELOPE_CARRIES_POLICY, BOTH);
}

/* A payload of size 0 carries neither kind. The byte past the envelope is a
 * map head, so a reader that looked past the payload would take it for one. */
static void test_an_empty_payload_is_refused(void)
{
    static uint8_t e[sizeof SUIT_POLICY_ENVELOPE_EMPTY + 1u];

    memcpy(e, SUIT_POLICY_ENVELOPE_EMPTY, sizeof SUIT_POLICY_ENVELOPE_EMPTY);
    e[sizeof SUIT_POLICY_ENVELOPE_EMPTY] = 0xA0u;
    refused(TFW_ERR_UNSUPPORTED, e, sizeof SUIT_POLICY_ENVELOPE_EMPTY, BOTH);
}

/* ---- unsupported functions (draft-ietf-suit-manifest-38 §6.1) ----
 *
 * A command, a condition or a parameter that suit-install does not hold in
 * this profile is refused, whether the draft defines it or not, and whether
 * soft failure is set or not. Each case is a whole envelope, built here and
 * validly signed under the caller's key. Arguments and values follow the
 * draft's CDDL, and a map's keys are in order: only the item a case names
 * gives the reader a reason to refuse. The shared sequence is read by the image
 * reader's code, whose tables are in test_suit.c. */
typedef struct {
    uint8_t  b[TFW_SUIT_ENVELOPE_MAX];
    uint16_t n;
} bytes_t;

typedef struct {
    const char *what;
    uint8_t     n;
    uint8_t     b[40];
} item_t;

/* Each a command and its argument: two elements of the sequence. */
static const item_t commands[] = {
    { "unknown command 99",             3u, { 0x18, 0x63, 0x0f } },
    { "unknown custom condition -257",  4u, { 0x39, 0x01, 0x00, 0x0f } },
    { "condition vendor-identifier",    2u, { 0x01, 0x0f } },
    { "condition class-identifier",     2u, { 0x02, 0x0f } },
    { "condition component-slot",       2u, { 0x05, 0x0f } },
    { "condition check-content",        2u, { 0x06, 0x0f } },
    { "condition abort",                2u, { 0x0e, 0x0f } },
    { "condition device-identifier",    3u, { 0x18, 0x18, 0x0f } },
    { "directive set-component-index",  2u, { 0x0c, 0x00 } },
    /* [h'<soft failure, then image match>', h'<abort>', nil] */
    { "directive try-each",             15u, { 0x0f, 0x83, 0x47, 0x84, 0x14, 0xa1, 0x0d, 0xf5,
                                               0x03, 0x0f, 0x43, 0x82, 0x0e, 0x0f, 0xf6 } },
    { "directive write",                2u, { 0x12, 0x0f } },
    { "directive copy",                 2u, { 0x16, 0x0f } },
    { "directive invoke",               2u, { 0x17, 0x0f } },
    { "directive swap",                 3u, { 0x18, 0x1f, 0x0f } },
    /* h'<soft failure, then image match>' */
    { "directive run-sequence",         10u, { 0x18, 0x20, 0x47, 0x84, 0x14, 0xa1, 0x0d, 0xf5,
                                               0x03, 0x0f } },
};

static const item_t parameters[] = {
    { "unknown parameter 99",           3u, { 0x18, 0x63, 0x00 } },
    { "unknown custom parameter -257",  4u, { 0x39, 0x01, 0x00, 0x00 } },
    { "parameter vendor-identifier",    18u, { 0x01, 0x50 } },
    { "parameter class-identifier",     18u, { 0x02, 0x50 } },
    /* h'<[-16, 32 bytes]>' */
    { "parameter image-digest",         39u, { 0x03, 0x58, 0x24, 0x82, 0x2f, 0x58, 0x20 } },
    { "parameter component-slot",       2u, { 0x05, 0x00 } },
    { "parameter strict-order",         2u, { 0x0c, 0xf5 } },
    { "parameter soft-failure",         2u, { 0x0d, 0xf5 } },
    { "parameter image-size",           2u, { 0x0e, 0x16 } },
    { "parameter content",              2u, { 0x12, 0x40 } },
    { "parameter source-component",     2u, { 0x16, 0x00 } },
    { "parameter invoke-args",          2u, { 0x17, 0x40 } },
    { "parameter device-identifier",    19u, { 0x18, 0x18, 0x50 } },
    { "parameter fetch-arguments",      3u, { 0x18, 0x19, 0x40 } },
};

#define COUNT(a) ((uint8_t)(sizeof (a) / sizeof (a)[0]))

/* Where SUIT_POLICY_MANIFEST holds what the builder takes from it. */
#define MAN_MEMBERS     3u      /* 1: 1, 2: 3, 3: common */
#define MAN_MEMBERS_LEN 96u
#define URI_PARAM       104u    /* 21: "#policy" */
#define URI_PARAM_LEN   9u
#define MANIFEST_OFFSET 122u
#define SOFT_FAILURE    13u
#define URI             21u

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

static void put_item(bytes_t *o, const item_t *i)
{
    put(o, i->b, i->n);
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

static uint8_t  built[sizeof SUIT_POLICY_ENVELOPE + 64u];
static uint8_t  built_pub[TFW_SUIT_KEY_LEN];

/* built: SUIT_POLICY_ENVELOPE with `inst` as its suit-install and, when there
 * is one, `validate` as its suit-validate; signed under built_pub. */
static uint16_t build_env(const bytes_t *inst, const bytes_t *validate)
{
    bytes_t        man  = { { 0u }, 0u };
    bytes_t        wrap = { { 0u }, 0u };
    const uint16_t tail = (uint16_t)(sizeof SUIT_POLICY_ENVELOPE - NAME_OFFSET);
    uint8_t        tbs[sizeof SUIT_POLICY_TBS];
    uint8_t        h[TFW_SHA256_LEN];
    uint8_t        priv[32];
    uint8_t        i;
    uint16_t       n;

    put1(&man, validate != NULL ? 0xA5u : 0xA4u);
    put(&man, &SUIT_POLICY_MANIFEST[MAN_MEMBERS], MAN_MEMBERS_LEN);
    if (validate != NULL) {
        put1(&man, 0x07u);
        put_bstr(&man, validate);
    }
    put1(&man, 0x14u);
    put_bstr(&man, inst);
    put_bstr(&wrap, &man);

    n = (uint16_t)(MANIFEST_OFFSET + wrap.n);
    TEST_ASSERT_TRUE((uint32_t)n + tail <= sizeof built);
    memcpy(built, SUIT_POLICY_ENVELOPE, MANIFEST_OFFSET);
    memcpy(&built[MANIFEST_OFFSET], wrap.b, wrap.n);
    memcpy(&built[n], &SUIT_POLICY_ENVELOPE[NAME_OFFSET], tail);

    for (i = 0u; i < sizeof priv; i++) {
        priv[i] = (uint8_t)(i + 1u);
    }
    TEST_ASSERT_EQUAL_INT(1, tfw_model_p256_public(priv, built_pub));
    /* The digest array is built[9..45); its hash, and the payload's copy of
     * the array, are the last 32 and 36 bytes. */
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(wrap.b, wrap.n, &built[13]));
    memcpy(tbs, SUIT_POLICY_TBS, sizeof tbs);
    memcpy(&tbs[sizeof tbs - 36u], &built[9], 36u);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(tbs, sizeof tbs, h));
    TEST_ASSERT_EQUAL_INT(1, tfw_model_p256_sign(priv, h, &built[SIG_OFFSET]));
    return (uint16_t)(n + tail);
}

static void assert_unsupported(const char *what, uint16_t n)
{
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;

    kind = UNSET;
    TEST_ASSERT_EQUAL_MESSAGE(TFW_ERR_UNSUPPORTED,
                              tfw_suit_read_integrated(built, n, built_pub, BOTH, &m, &payload,
                                                       &kind), what);
    TEST_ASSERT_NULL_MESSAGE(payload, what);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNSET, kind, what);
}

/* The bytes of an item's label. */
static uint8_t label_len(const item_t *i)
{
    if (i->b[0] < 0x18u) { return 1u; }
    return i->b[0] == 0x18u ? 2u : 3u;
}

/* Where a label stands in a map's key order: a negative one is last. */
static uint8_t key_of(const item_t *i)
{
    if (i->b[0] < 0x18u) { return i->b[0]; }
    return i->b[0] == 0x18u ? i->b[1] : 0xFFu;
}

/* 20, {21: "#policy"}, with soft failure set or not, and `item`, when there is
 * one, at its place in the key order. Soft failure as the item is written
 * once. */
static void put_override(bytes_t *o, uint8_t soft, const item_t *item)
{
    static const uint8_t soft_failure[2] = { SOFT_FAILURE, 0xf5u };   /* 13: true */
    uint8_t              key;

    if (item != NULL && key_of(item) == SOFT_FAILURE) {
        soft = 1u;
        item = NULL;
    }
    key = item != NULL ? key_of(item) : 0u;
    put1(o, 0x14u);
    put1(o, (uint8_t)(0xA1u + (soft != 0u ? 1u : 0u) + (item != NULL ? 1u : 0u)));
    if (item != NULL && key < SOFT_FAILURE) { put_item(o, item); }
    if (soft != 0u) { put(o, soft_failure, sizeof soft_failure); }
    if (item != NULL && key > SOFT_FAILURE && key < URI) { put_item(o, item); }
    put(o, &SUIT_POLICY_MANIFEST[URI_PARAM], URI_PARAM_LEN);
    if (item != NULL && key > URI) { put_item(o, item); }
}

static const uint8_t fetch_match[4] = { 0x15u, 0x0fu, 0x03u, 0x0fu };

static void test_the_built_envelope_is_the_vectors_and_reads(void)
{
    bytes_t             seq = { { 0u }, 0u };
    tfw_suit_manifest_t m;
    const uint8_t      *payload = 0;
    uint16_t            n;

    put1(&seq, 0x86u);
    put_override(&seq, 0u, NULL);
    put(&seq, fetch_match, sizeof fetch_match);
    n = build_env(&seq, NULL);
    TEST_ASSERT_EQUAL_UINT16(sizeof SUIT_POLICY_ENVELOPE, n);
    TEST_ASSERT_EQUAL_MEMORY(&SUIT_POLICY_ENVELOPE[MANIFEST_OFFSET], &built[MANIFEST_OFFSET],
                             sizeof SUIT_POLICY_ENVELOPE - MANIFEST_OFFSET);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_suit_read_integrated(built, n, built_pub, BOTH, &m, &payload,
                                                       &kind));
}

/* First, in place of the fetch, in place of the image match, and last, each
 * without soft failure and with it. Only the two middle positions without soft
 * failure reach a command check: the fetch's and the image match's. First and
 * last, the sequence has eight elements and its length is refused; with soft
 * failure in a middle position, the override map has two entries and its length
 * is refused.
 * test_suit_integrated_mutate.c swaps one supported command for another. */
static void test_an_unsupported_command_in_install_is_refused(void)
{
    uint8_t i, soft, at;

    for (i = 0u; i < COUNT(commands); i++) {
        for (soft = 0u; soft < 2u; soft++) {
            for (at = 0u; at < 4u; at++) {
                bytes_t seq = { { 0u }, 0u };

                put1(&seq, (at == 0u || at == 3u) ? 0x88u : 0x86u);
                if (at == 0u) { put_item(&seq, &commands[i]); }
                put_override(&seq, soft, NULL);
                if (at == 1u) { put_item(&seq, &commands[i]); } else { put(&seq, &fetch_match[0], 2u); }
                if (at == 2u) { put_item(&seq, &commands[i]); } else { put(&seq, &fetch_match[2], 2u); }
                if (at == 3u) { put_item(&seq, &commands[i]); }
                assert_unsupported(commands[i].what, build_env(&seq, NULL));
            }
        }
    }
}

/* Beside the URI, where the override map's length is refused before a label is
 * read; then as the map's one entry, where the label check refuses it: its
 * label before the URI's value, and its own label and value. */
static void test_an_unsupported_parameter_in_install_is_refused(void)
{
    uint8_t i, soft;

    for (i = 0u; i < COUNT(parameters); i++) {
        const item_t *p     = &parameters[i];
        bytes_t       label = { { 0u }, 0u };
        bytes_t       pair  = { { 0u }, 0u };

        for (soft = 0u; soft < 2u; soft++) {
            bytes_t seq = { { 0u }, 0u };

            put1(&seq, 0x86u);
            put_override(&seq, soft, p);
            put(&seq, fetch_match, sizeof fetch_match);
            assert_unsupported(p->what, build_env(&seq, NULL));
        }

        put1(&label, 0x86u);
        put1(&label, 0x14u);
        put1(&label, 0xA1u);
        put(&label, p->b, label_len(p));
        put(&label, &SUIT_POLICY_MANIFEST[URI_PARAM + 1u], URI_PARAM_LEN - 1u);
        put(&label, fetch_match, sizeof fetch_match);
        assert_unsupported(p->what, build_env(&label, NULL));

        put1(&pair, 0x86u);
        put1(&pair, 0x14u);
        put1(&pair, 0xA1u);
        put_item(&pair, p);
        put(&pair, fetch_match, sizeof fetch_match);
        assert_unsupported(p->what, build_env(&pair, NULL));
    }
}

/* The profile has no suit-validate: a manifest that carries one beside a good
 * suit-install is refused, whatever the sequence holds: first the sequence the
 * reader accepts as suit-install, then each refused command. */
static void test_a_validate_sequence_is_refused(void)
{
    static const uint8_t soft_failure[5] = { 0x84u, 0x14u, 0xa1u, 0x0du, 0xf5u };
    uint8_t              i, soft;
    bytes_t              inst = { { 0u }, 0u };

    put1(&inst, 0x86u);
    put_override(&inst, 0u, NULL);
    put(&inst, fetch_match, sizeof fetch_match);
    assert_unsupported("suit-validate", build_env(&inst, &inst));

    for (i = 0u; i < COUNT(commands); i++) {
        for (soft = 0u; soft < 2u; soft++) {
            bytes_t val = { { 0u }, 0u };

            if (soft != 0u) {
                put(&val, soft_failure, sizeof soft_failure);
            } else {
                put1(&val, 0x82u);
            }
            put_item(&val, &commands[i]);
            assert_unsupported(commands[i].what, build_env(&inst, &val));
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_built_envelope_is_the_vectors_and_reads);
    RUN_TEST(test_an_unsupported_command_in_install_is_refused);
    RUN_TEST(test_an_unsupported_parameter_in_install_is_refused);
    RUN_TEST(test_a_validate_sequence_is_refused);
    RUN_TEST(test_the_vectors_are_where_the_offsets_say);
    RUN_TEST(test_a_good_envelope_under_its_key_is_read);
    RUN_TEST(test_the_board_key_is_refused_for_a_policy_envelope);
    RUN_TEST(test_the_image_reader_refuses_a_policy_envelope);
    RUN_TEST(test_the_policy_key_does_not_verify_an_image);
    RUN_TEST(test_a_flipped_signature_is_refused);
    RUN_TEST(test_a_flipped_manifest_is_refused);
    RUN_TEST(test_a_payload_digest_mismatch_is_refused);
    RUN_TEST(test_a_detached_payload_is_refused);
    RUN_TEST(test_a_payload_under_another_name_is_refused);
    RUN_TEST(test_a_payload_of_the_wrong_size_is_refused);
    RUN_TEST(test_every_truncation_is_refused);
    RUN_TEST(test_trailing_bytes_are_refused);
    RUN_TEST(test_an_envelope_past_the_bound_is_refused);
    RUN_TEST(test_a_policy_set_is_read_as_a_policy_set);
    RUN_TEST(test_a_script_is_read_as_a_script);
    RUN_TEST(test_a_kind_the_caller_does_not_expect_is_refused);
    RUN_TEST(test_the_image_class_is_refused);
    RUN_TEST(test_another_boards_policy_class_is_refused);
    RUN_TEST(test_a_class_of_all_zero_is_refused);
    RUN_TEST(test_another_vendor_is_refused);
    RUN_TEST(test_the_class_is_held_before_the_payload);
    RUN_TEST(test_a_policy_class_carrying_a_script_is_refused);
    RUN_TEST(test_a_script_class_carrying_a_policy_set_is_refused);
    RUN_TEST(test_an_empty_payload_is_refused);
    return UNITY_END();
}
