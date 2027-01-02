/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The manifest reader of a hybrid board: src/core/suit.c with
 * src/core/suit_sig_hybrid.c, on testdata/suit_hybrid_vectors.h.
 *
 * A hybrid image reads an ES256 block and then the board's post-quantum block,
 * both over the wrapper's one digest, and nothing else. Every envelope here is
 * read from an allocation of its own length, so the address sanitizer sees a
 * read past it, and every refusal leaves *out as it was.
 *
 * tfw_crypto_verify_image_pq is this file's, over tfw_hsslms_verify: the key a
 * board stores is its provider's to find.
 */
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "atecc.h"
#include "atecc608a_model.h"
#include "emit.h"
#include "hsslms.h"
#include "tfw/boot.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "suit.h"
#include "suit_cbor.h"
#include "suit_vectors.h"
#include "suit_hybrid_vectors.h"

#define DIGEST_AT   8u      /* the wrapper's first member, bstr head included */
#define DIGEST_LEN  38u
#define ES_SIG_AT   58u     /* in SUIT_HYBRID_ENVELOPE */
#define PQ_SIG_AT   137u
#define PQ_SIG_LEN  TFW_SUIT_PQ_SIG_MAX
#define OLD_SIG_AT  57u     /* in an envelope of suit_vectors.h */
#define KID_LEN     32u     /* the longest key id read */
#define SHARED_AT   19u     /* in SUIT_MANIFEST: the shared sequence, to its end */

static uint8_t test_handoff[TFW_BOOT_HANDOFF_LEN];
uint8_t *tfw_hal_handoff_block(void) { return test_handoff; }

static uint8_t  pq_pub[TFW_HSSLMS_PUB_LEN];
static uint8_t  env[2u * TFW_SUIT_ENVELOPE_LIMIT];
static uint16_t env_len;
/* For a manifest this file makes, which no vector signs: the bytes the second
 * signature would be over. Empty, the second check is HSS/LMS. */
static uint8_t  pq_tbs[64];
static size_t   pq_tbs_len;

static const uint8_t ES256[]     = { 0xA1u, 0x01u, 0x26u };           /* {1: -7} */
static const uint8_t HSS_LMS[]   = { 0xA1u, 0x01u, 0x38u, 0x2Du };    /* {1: -46} */

tfw_status_t tfw_crypto_verify_image_pq(const uint8_t *tbs, uint16_t tbs_len,
                                        const uint8_t *sig, uint16_t sig_len)
{
    if (pq_tbs_len != 0u) {
        return tbs_len == pq_tbs_len && memcmp(tbs, pq_tbs, tbs_len) == 0 ? TFW_OK : TFW_ERR_CRYPTO;
    }
    return tfw_hsslms_verify(pq_pub, sizeof pq_pub, tbs, tbs_len, sig, sig_len);
}

void setUp(void)
{
    tfw_model_reset();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, SUIT_PUB);
    memcpy(pq_pub, SUIT_HYBRID_PQ_PUB, sizeof pq_pub);
    memcpy(env, SUIT_HYBRID_ENVELOPE, sizeof SUIT_HYBRID_ENVELOPE);
    env_len = sizeof SUIT_HYBRID_ENVELOPE;
    pq_tbs_len = 0u;
}

void tearDown(void) {}

/* The first `len` bytes of env, in an allocation that ends where they do. */
static tfw_status_t read_len(uint16_t len, tfw_suit_manifest_t *m)
{
    uint8_t     *own = malloc(len);
    tfw_status_t st;

    TEST_ASSERT_TRUE(own != NULL || len == 0u);
    if (len != 0u) {
        memcpy(own, env, len);
    }
    st = tfw_suit_read(own, len, m);
    free(own);
    return st;
}

static void assert_reads(void)
{
    tfw_suit_manifest_t m;

    TEST_ASSERT_EQUAL(TFW_OK, read_len(env_len, &m));
    TEST_ASSERT_EQUAL_UINT32(7u, m.seq);
    TEST_ASSERT_EQUAL_UINT32(sizeof SUIT_IMAGE, m.image_size);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_IMAGE_DIGEST, m.image_digest, sizeof m.image_digest);
}

static void assert_refused(tfw_status_t want, const char *what)
{
    tfw_suit_manifest_t m;
    tfw_suit_manifest_t was;

    memset(&m, 0xA5, sizeof m);
    was = m;
    TEST_ASSERT_EQUAL_MESSAGE(want, read_len(env_len, &m), what);
    TEST_ASSERT_EQUAL_MEMORY(&was, &m, sizeof m);
}

/* An authentication block to build an envelope of. */
typedef struct {
    const uint8_t *prot;
    uint16_t       prot_len;
    const uint8_t *sig;
    uint16_t       sig_len;
    uint8_t        kid_len;    /* 0: an empty unprotected header */
    uint8_t        tail;       /* zero bytes behind the signature */
} block_t;

#define ES_BLOCK(from)    { ES256, sizeof ES256, &(from)[OLD_SIG_AT], TFW_SIG_LEN, 0u, 0u }
#define PQ_BLOCK(sig, n)  { HSS_LMS, sizeof HSS_LMS, (sig), (n), 0u, 0u }

static const block_t ES = ES_BLOCK(SUIT_ENVELOPE);
static const block_t PQ = PQ_BLOCK(&SUIT_HYBRID_ENVELOPE[PQ_SIG_AT], PQ_SIG_LEN);

static uint16_t put(uint8_t *at, const uint8_t *from, uint16_t n)
{
    memcpy(at, from, n);
    return n;
}

static uint16_t put_bstr_head(uint8_t *at, uint16_t n)
{
    if (n < 24u) {
        at[0] = (uint8_t)(0x40u + n);
        return 1u;
    }
    if (n < 256u) {
        at[0] = 0x58u;
        at[1] = (uint8_t)n;
        return 2u;
    }
    at[0] = 0x59u;
    at[1] = (uint8_t)(n >> 8);
    at[2] = (uint8_t)n;
    return 3u;
}

static uint16_t put_bstr(uint8_t *at, const uint8_t *from, uint16_t n)
{
    uint16_t head = put_bstr_head(at, n);

    return (uint16_t)(head + put(&at[head], from, n));
}

static uint16_t put_block(uint8_t *at, const block_t *b)
{
    static const uint8_t kid[KID_LEN + 1u];
    static uint8_t       cose[TFW_SUIT_ENVELOPE_LIMIT];
    uint16_t             n = 0u;

    cose[n++] = 0xD2u;                                   /* 18([ */
    cose[n++] = 0x84u;
    n = (uint16_t)(n + put_bstr_head(&cose[n], b->prot_len));
    n = (uint16_t)(n + put(&cose[n], b->prot, b->prot_len));
    if (b->kid_len == 0u) {
        cose[n++] = 0xA0u;
    } else {
        cose[n++] = 0xA1u;                               /* {4: kid} */
        cose[n++] = 0x04u;
        n = (uint16_t)(n + put_bstr_head(&cose[n], b->kid_len));
        n = (uint16_t)(n + put(&cose[n], kid, b->kid_len));
    }
    cose[n++] = 0xF6u;                                   /* nil */
    n = (uint16_t)(n + put_bstr_head(&cose[n], b->sig_len));
    n = (uint16_t)(n + put(&cose[n], b->sig, b->sig_len));
    memset(&cose[n], 0, b->tail);
    n = (uint16_t)(n + b->tail);

    return put_bstr(at, cose, n);
}

/* env: the wrapper `auth` and the wrapped manifest `man`. */
static void put_members(const uint8_t *auth, uint16_t auth_len, const uint8_t *man, uint16_t man_len)
{
    static const uint8_t head[4] = { 0xD8u, 0x6Bu, 0xA2u, 0x02u };

    env_len = put(env, head, sizeof head);
    env_len = (uint16_t)(env_len + put_bstr(&env[env_len], auth, auth_len));
    env[env_len++] = 0x03u;
    env_len = (uint16_t)(env_len + put(&env[env_len], man, man_len));
}

/* env: the wrapper `auth` and the manifest that ends `from`. */
static void put_envelope(const uint8_t *auth, uint16_t auth_len, const uint8_t *from)
{
    put_members(auth, auth_len, &from[sizeof SUIT_ENVELOPE - sizeof SUIT_MANIFEST],
                sizeof SUIT_MANIFEST);
}

/* env: the digest and the manifest of `from`, an envelope of suit_vectors.h,
 * and these blocks between them. */
static void build_from(const uint8_t *from, const block_t *blocks, uint8_t count)
{
    static uint8_t auth[sizeof env];
    uint16_t       n = 0u;
    uint8_t        i;

    auth[n++] = (uint8_t)(0x81u + count);
    n = (uint16_t)(n + put(&auth[n], &from[DIGEST_AT - 1u], DIGEST_LEN));
    for (i = 0u; i < count; i++) {
        n = (uint16_t)(n + put_block(&auth[n], &blocks[i]));
    }
    put_envelope(auth, n, from);
}

static void build(const block_t *blocks, uint8_t count)
{
    build_from(SUIT_ENVELOPE, blocks, count);
}

/* What the others build is the vector, so a refusal is of the thing changed. */
static void test_the_builder_gives_the_vector(void)
{
    const block_t both[] = { ES, PQ };

    memset(env, 0, sizeof env);
    build(both, 2u);
    TEST_ASSERT_EQUAL_UINT16(sizeof SUIT_HYBRID_ENVELOPE, env_len);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_HYBRID_ENVELOPE, env, sizeof SUIT_HYBRID_ENVELOPE);
}

static void test_a_hybrid_envelope_reads(void)
{
    assert_reads();
}

/* A key id is outside both signatures. With the longest one in each block this
 * is the longest envelope the profile gives, and it is inside the bound. */
static void test_a_key_id_in_both_blocks_reads(void)
{
    block_t both[] = { ES, PQ };

    both[0].kid_len = KID_LEN;
    both[1].kid_len = KID_LEN;
    build(both, 2u);
    TEST_ASSERT_TRUE(env_len > sizeof SUIT_HYBRID_ENVELOPE + 2u * KID_LEN);
    TEST_ASSERT_TRUE(env_len <= TFW_SUIT_ENVELOPE_MAX);
    assert_reads();

    both[1].kid_len = KID_LEN + 1u;
    build(both, 2u);
    assert_refused(TFW_ERR_RANGE, "a key id one byte too long");
}

/* env: the vector's manifest with a component identifier of `parts` parts of
 * `part_len` bytes, the largest sequence number and size, and the longest key
 * id in both blocks, signed by a key made here. */
static void build_component(uint8_t parts, uint8_t part_len)
{
    static const uint8_t u32_max[] = { 0x1Au, 0xFFu, 0xFFu, 0xFFu, 0xFFu };
    static const uint8_t part[24];
    static uint8_t       auth[sizeof env];
    uint8_t              inner[128], common[256], body[256], man[256], tbs[64];
    uint8_t              priv[32], pub[64], hash[32], sig[TFW_SIG_LEN];
    block_t              both[] = { ES, PQ };
    uint16_t             n, k;

    n = put(inner, &SUIT_MANIFEST[SHARED_AT], sizeof SUIT_MANIFEST - SHARED_AT - 2u);
    n = (uint16_t)(n + put(&inner[n], u32_max, sizeof u32_max));          /* 14: size */

    k = put(common, (const uint8_t[]){ 0xA2u, 0x02u, 0x81u, (uint8_t)(0x80u + parts) }, 4u);
    while (parts-- != 0u) {
        k = (uint16_t)(k + put_bstr(&common[k], part, part_len));
    }
    common[k++] = 0x04u;
    k = (uint16_t)(k + put_bstr(&common[k], inner, n));

    n = put(body, (const uint8_t[]){ 0xA3u, 0x01u, 0x01u, 0x02u }, 4u);
    n = (uint16_t)(n + put(&body[n], u32_max, sizeof u32_max));
    body[n++] = 0x03u;
    n = (uint16_t)(n + put_bstr(&body[n], common, k));
    k = put_bstr(man, body, n);

    tfw_model_p256_key("the component test's image key", priv, pub);
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, pub);
    n = (uint16_t)tfw_suit_emit_tbs(tbs, sizeof tbs, man, k);
    TEST_ASSERT_NOT_EQUAL(0u, n);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(tbs, n, hash));
    TEST_ASSERT_EQUAL_INT(1, tfw_model_p256_sign(priv, hash, sig));
    pq_tbs_len = tfw_suit_emit_tbs_pq(pq_tbs, sizeof pq_tbs, man, k, TFW_SUIT_PQ_ALG);
    TEST_ASSERT_NOT_EQUAL(0u, pq_tbs_len);

    both[0].sig     = sig;
    both[0].kid_len = KID_LEN;
    both[1].kid_len = KID_LEN;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(man, k, hash));
    n = 0u;
    auth[n++] = 0x83u;
    n = (uint16_t)(n + put(&auth[n], &SUIT_ENVELOPE[DIGEST_AT - 1u], DIGEST_LEN - sizeof hash));
    n = (uint16_t)(n + put(&auth[n], hash, sizeof hash));
    n = (uint16_t)(n + put_block(&auth[n], &both[0]));
    n = (uint16_t)(n + put_block(&auth[n], &both[1]));
    put_members(auth, n, man, k);
}

/* The longest envelope of all: every member at its longest. */
static void test_the_longest_component_identifier_reads(void)
{
    tfw_suit_manifest_t m;

    build_component(TFW_SUIT_COMPONENT_PARTS_MAX, TFW_SUIT_COMPONENT_PART_MAX);
    TEST_ASSERT_EQUAL_UINT16(2157u, env_len);            /* as src/core/suit.h states */
    TEST_ASSERT_TRUE(env_len <= TFW_SUIT_ENVELOPE_MAX);
    TEST_ASSERT_EQUAL(TFW_OK, read_len(env_len, &m));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, m.seq);
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, m.image_size);
    TEST_ASSERT_EQUAL_MEMORY(SUIT_IMAGE_DIGEST, m.image_digest, sizeof m.image_digest);

    build_component(TFW_SUIT_COMPONENT_PARTS_MAX, TFW_SUIT_COMPONENT_PART_MAX + 1u);
    TEST_ASSERT_TRUE(env_len <= TFW_SUIT_ENVELOPE_MAX);
    assert_refused(TFW_ERR_RANGE, "a part one byte too long");
    build_component(TFW_SUIT_COMPONENT_PARTS_MAX + 1u, TFW_SUIT_COMPONENT_PART_MAX);
    TEST_ASSERT_TRUE(env_len <= TFW_SUIT_ENVELOPE_MAX);
    assert_refused(TFW_ERR_UNSUPPORTED, "a part too many");
}

static void test_without_the_second_block_is_refused(void)
{
    build(&ES, 1u);
    TEST_ASSERT_EQUAL_UINT16(sizeof SUIT_ENVELOPE, env_len);
    assert_refused(TFW_ERR_UNSUPPORTED, "the classical envelope");
}

static void test_without_the_first_block_is_refused(void)
{
    build(&PQ, 1u);
    assert_refused(TFW_ERR_UNSUPPORTED, "the post-quantum block alone");
}

static void test_swapped_blocks_are_refused(void)
{
    const block_t swapped[] = { PQ, ES };

    build(swapped, 2u);
    assert_refused(TFW_ERR_UNSUPPORTED, "swapped");
}

static void test_a_third_block_is_refused(void)
{
    const block_t three[] = { ES, PQ, ES };

    build(three, 3u);
    TEST_ASSERT_TRUE(env_len <= TFW_SUIT_ENVELOPE_MAX);
    assert_refused(TFW_ERR_UNSUPPORTED, "an array of four");
    env[DIGEST_AT - 1u] = 0x83u;
    assert_refused(TFW_ERR_UNSUPPORTED, "an array of three, and bytes behind it");
}

static void test_the_same_algorithm_twice_is_refused(void)
{
    /* Two whole post-quantum blocks are past the bound; short ones are not. */
    const block_t es[] = { ES, ES };
    const block_t pq[] = { PQ_BLOCK(SUIT_HYBRID_ENVELOPE, 64u), PQ };

    build(es, 2u);
    assert_refused(TFW_ERR_UNSUPPORTED, "ES256 twice");
    build(pq, 2u);
    TEST_ASSERT_TRUE(env_len <= TFW_SUIT_ENVELOPE_MAX);
    assert_refused(TFW_ERR_UNSUPPORTED, "HSS/LMS twice");
}

static void test_a_flipped_byte_of_either_signature_is_refused(void)
{
    uint16_t i;

    for (i = 0u; i < TFW_SIG_LEN; i = (uint16_t)(i + 7u)) {
        env[ES_SIG_AT + i] ^= 0x01u;
        assert_refused(TFW_ERR_CRYPTO, "ES256");
        env[ES_SIG_AT + i] ^= 0x01u;
    }
    /* A step below the 32 bytes of a hash: one byte of every value. */
    for (i = 0u; i < PQ_SIG_LEN; i = (uint16_t)(i + 31u)) {
        env[PQ_SIG_AT + i] ^= 0x01u;
        assert_refused(TFW_ERR_CRYPTO, "HSS/LMS");
        env[PQ_SIG_AT + i] ^= 0x01u;
    }
    assert_reads();
}

/* Four genuine signatures, two over each manifest's digest. Only a pair over
 * the digest in the wrapper reads. */
static void test_blocks_over_two_digests_are_refused(void)
{
    const block_t other_es = ES_BLOCK(SUIT_ENVELOPE_CLASS_328P);
    const block_t other_pq = PQ_BLOCK(SUIT_HYBRID_PQ_SIG_CLASS_328P, PQ_SIG_LEN);
    const block_t others[] = { other_es, other_pq };
    const block_t first[]  = { other_es, PQ };
    const block_t second[] = { ES, other_pq };

    build_from(SUIT_ENVELOPE_CLASS_328P, others, 2u);
    assert_reads();
    build(first, 2u);
    assert_refused(TFW_ERR_CRYPTO, "ES256 over another digest");
    build(second, 2u);
    assert_refused(TFW_ERR_CRYPTO, "HSS/LMS over another digest");
    build(others, 2u);
    assert_refused(TFW_ERR_CRYPTO, "both over another digest");
}

static void test_another_post_quantum_algorithm_is_refused(void)
{
    static const uint8_t next[]     = { 0xA1u, 0x01u, 0x38u, 0x2Eu };          /* {1: -47} */
    static const uint8_t positive[] = { 0xA1u, 0x01u, 0x18u, 0x2Du };          /* {1: 45} */
    static const uint8_t longer[]   = { 0xA1u, 0x01u, 0x39u, 0x00u, 0x2Du };   /* -46 in three bytes */
    static const uint8_t behind[]   = { 0xA1u, 0x01u, 0x38u, 0x2Du, 0x00u };   /* -46, and a byte */
    static const struct { const uint8_t *prot; uint16_t len; } other[] = {
        { next, sizeof next }, { positive, sizeof positive }, { longer, sizeof longer },
        { behind, sizeof behind }, { HSS_LMS, 0u }, { HSS_LMS, sizeof HSS_LMS - 1u },
    };
    block_t both[] = { ES, PQ };
    uint8_t i;

    for (i = 0u; i < sizeof other / sizeof other[0]; i++) {
        both[1].prot     = other[i].prot;
        both[1].prot_len = other[i].len;
        build(both, 2u);
        assert_refused(TFW_ERR_UNSUPPORTED, "the protected header");
    }
}

/* The envelope cut at every byte; the wrapper cut at every byte, in an envelope
 * whose own lengths agree; and the second signature cut, where every length
 * agrees and only its algorithm can tell. */
static void test_every_prefix_is_refused(void)
{
    static uint8_t      auth[sizeof SUIT_HYBRID_ENVELOPE];
    const uint16_t      auth_len = sizeof SUIT_HYBRID_ENVELOPE - sizeof SUIT_MANIFEST - DIGEST_AT;
    tfw_suit_manifest_t m;
    block_t             both[] = { ES, PQ };
    uint16_t            n;

    for (n = 0u; n < sizeof SUIT_HYBRID_ENVELOPE; n++) {
        TEST_ASSERT_EQUAL(TFW_ERR_RANGE, read_len(n, &m));
    }
    memcpy(auth, &SUIT_HYBRID_ENVELOPE[DIGEST_AT - 1u], auth_len);
    for (n = 0u; n < auth_len; n++) {
        put_envelope(auth, n, SUIT_ENVELOPE);
        assert_refused(TFW_ERR_RANGE, "the wrapper");
    }
    put_envelope(auth, auth_len, SUIT_ENVELOPE);
    assert_reads();
    for (n = 0u; n < PQ_SIG_LEN; n = (uint16_t)(n + 25u)) {
        both[1].sig_len = n;
        build(both, 2u);
        assert_refused(TFW_ERR_CRYPTO, "the second signature");
    }
}

static void test_an_envelope_past_the_bound_is_refused(void)
{
    tfw_suit_manifest_t m;

    TEST_ASSERT_EQUAL_UINT16(2176u, TFW_SUIT_ENVELOPE_MAX);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, read_len(TFW_SUIT_ENVELOPE_MAX, &m));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, read_len(TFW_SUIT_ENVELOPE_MAX + 1u, &m));
}

static void test_a_signature_past_the_boards_longest_is_refused(void)
{
    static uint8_t longer[PQ_SIG_LEN + 1u];
    const block_t  both[] = { ES, PQ_BLOCK(longer, sizeof longer) };

    memcpy(longer, PQ.sig, PQ_SIG_LEN);
    build(both, 2u);
    TEST_ASSERT_TRUE(env_len <= TFW_SUIT_ENVELOPE_MAX);
    assert_refused(TFW_ERR_RANGE, "one byte too many");
}

static void test_a_byte_behind_the_second_signature_is_refused(void)
{
    block_t both[] = { ES, PQ };

    both[1].tail = 1u;
    build(both, 2u);
    assert_refused(TFW_ERR_UNSUPPORTED, "inside the second block");
}

/* Each key alone does not carry the image. */
static void test_an_unset_key_of_either_kind_is_refused(void)
{
    static const uint8_t erased[sizeof SUIT_PUB] = { 0u };

    memset(pq_pub, 0xFF, sizeof pq_pub);
    assert_refused(TFW_ERR_UNSUPPORTED, "the post-quantum key");

    memcpy(pq_pub, SUIT_HYBRID_PQ_PUB, sizeof pq_pub);
    tfw_model_set_stored_pubkey(TFW_ATECC_SLOT_IMAGE, erased);
    assert_refused(TFW_ERR_CRYPTO, "the ES256 key");
}

/* The build's own envelope (tools/suit-emit), as make suit-envelope writes it. */
static void test_the_emitters_hybrid_envelope_reads(void)
{
    size_t n;

    memset(env, 0, sizeof env);
    n = tfw_suit_emit_envelope_hybrid(env, TFW_SUIT_ENVELOPE_MAX, SUIT_MANIFEST, sizeof SUIT_MANIFEST,
                                      &SUIT_HYBRID_ENVELOPE[ES_SIG_AT], TFW_SUIT_PQ_ALG,
                                      &SUIT_HYBRID_ENVELOPE[PQ_SIG_AT], PQ_SIG_LEN);
    TEST_ASSERT_NOT_EQUAL(0u, n);
    env_len = (uint16_t)n;
    assert_reads();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_builder_gives_the_vector);
    RUN_TEST(test_a_hybrid_envelope_reads);
    RUN_TEST(test_a_key_id_in_both_blocks_reads);
    RUN_TEST(test_the_longest_component_identifier_reads);
    RUN_TEST(test_without_the_second_block_is_refused);
    RUN_TEST(test_without_the_first_block_is_refused);
    RUN_TEST(test_swapped_blocks_are_refused);
    RUN_TEST(test_a_third_block_is_refused);
    RUN_TEST(test_the_same_algorithm_twice_is_refused);
    RUN_TEST(test_a_flipped_byte_of_either_signature_is_refused);
    RUN_TEST(test_blocks_over_two_digests_are_refused);
    RUN_TEST(test_another_post_quantum_algorithm_is_refused);
    RUN_TEST(test_every_prefix_is_refused);
    RUN_TEST(test_an_envelope_past_the_bound_is_refused);
    RUN_TEST(test_a_signature_past_the_boards_longest_is_refused);
    RUN_TEST(test_a_byte_behind_the_second_signature_is_refused);
    RUN_TEST(test_an_unset_key_of_either_kind_is_refused);
    RUN_TEST(test_the_emitters_hybrid_envelope_reads);
    return UNITY_END();
}
