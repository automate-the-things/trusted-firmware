/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The image hashes BL2 recorded, read from TF-M's Initial Attestation token
 * (#1555). Each token here is built by a small CBOR writer in the shape TF-M
 * writes: COSE_Sign1 over a map of integer labels, whose claim -75006 (the
 * software components in the profile PSA_IOT_1) holds one map per image. A refused token leaves both hashes zero, whatever the output
 * held before. Every token is read from a heap copy of its exact length, so
 * the address sanitizer sees a read past it. The last tests ask for the token
 * as the partition does, through a fake of the attestation service's call.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "psa/initial_attestation.h"
#include "../../src/tz/tfm/dice_boot_record.h"

/* A SHA-256's length, as a literal: a changed define fails. */
#define HASH_LEN 32u

/* CBOR major types (RFC 8949, section 3.1). */
enum { UINT = 0, NINT = 1, BSTR = 2, TSTR = 3, ARRAY = 4, MAP = 5, TAG = 6 };

typedef struct {
    uint8_t b[1024];
    size_t  n;
} buf_t;

/* CBOR writes -75006 as a negative integer with this argument. */
#define SW_COMPONENTS 75005u

/* One entry of that claim. A NULL text or a zero hash_len leaves it out. */
typedef struct {
    const char    *type;
    const uint8_t *hash;
    size_t         hash_len;
    const char    *desc;
} component_t;

static uint8_t                secure_hash[HASH_LEN + 1u];
static uint8_t                non_secure_hash[HASH_LEN + 1u];
static tfw_dice_boot_record_t got;

void setUp(void)
{
    for (size_t i = 0; i < sizeof secure_hash; i++) {
        secure_hash[i]     = (uint8_t)(1u + i);
        non_secure_hash[i] = (uint8_t)(0x81u + i);
    }
    memset(&got, 0xEE, sizeof got);
}
void tearDown(void) {}

static void put(buf_t *w, const void *p, size_t n)
{
    TEST_ASSERT_LESS_OR_EQUAL(sizeof w->b - w->n, n);
    memcpy(&w->b[w->n], p, n);
    w->n += n;
}

static void put_byte(buf_t *w, unsigned v)
{
    uint8_t b = (uint8_t)v;

    put(w, &b, 1u);
}

/* An item's head: its major type and its argument, in the shortest form. */
static void head(buf_t *w, unsigned major, uint32_t arg)
{
    if (arg < 24u) {
        put_byte(w, major << 5 | arg);
    } else if (arg < 0x100u) {
        put_byte(w, major << 5 | 24u);
        put_byte(w, arg);
    } else if (arg < 0x10000u) {
        put_byte(w, major << 5 | 25u);
        put_byte(w, arg >> 8);
        put_byte(w, arg & 0xFFu);
    } else {
        put_byte(w, major << 5 | 26u);
        put_byte(w, arg >> 24);
        put_byte(w, (arg >> 16) & 0xFFu);
        put_byte(w, (arg >> 8) & 0xFFu);
        put_byte(w, arg & 0xFFu);
    }
}

static void bytes(buf_t *w, const void *p, size_t n)
{
    head(w, BSTR, (uint32_t)n);
    put(w, p, n);
}

static void text(buf_t *w, const char *s)
{
    head(w, TSTR, (uint32_t)strlen(s));
    put(w, s, strlen(s));
}

static void component(buf_t *w, const component_t *c)
{
    static const uint8_t signer[HASH_LEN] = { 0x55 };

    head(w, MAP, 2u + (c->type != NULL) + (c->hash_len != 0u) + (c->desc != NULL));
    if (c->type != NULL) {
        head(w, UINT, 1u);
        text(w, c->type);
    }
    head(w, UINT, 4u);
    text(w, "2.3.1");
    head(w, UINT, 5u);
    bytes(w, signer, sizeof signer);
    if (c->desc != NULL) {
        head(w, UINT, 6u);
        text(w, c->desc);
    }
    if (c->hash_len != 0u) {
        head(w, UINT, 2u);
        bytes(w, c->hash, c->hash_len);
    }
}

/* The components' claim and its n components. */
static void components(buf_t *w, const component_t *c, size_t n)
{
    head(w, NINT, SW_COMPONENTS);
    head(w, ARRAY, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        component(w, &c[i]);
    }
}

/* The signed envelope over a payload. */
static void envelope(buf_t *w, const buf_t *payload)
{
    static const uint8_t alg[]   = { 0xA1, 0x01, 0x26 };
    static const uint8_t sig[64] = { 0x77 };

    w->n = 0;
    head(w, TAG, 18u);
    head(w, ARRAY, 4u);
    bytes(w, alg, sizeof alg);
    head(w, MAP, 0u);
    bytes(w, payload->b, payload->n);
    bytes(w, sig, sizeof sig);
}

/* The claims TF-M writes beside the components, and the components last. */
static void token(buf_t *w, const component_t *c, size_t n)
{
    static const uint8_t fixed[HASH_LEN] = { 0x33 };
    buf_t payload = { .n = 0 };

    head(&payload, MAP, 5u);
    head(&payload, UINT, 10u);
    bytes(&payload, fixed, sizeof fixed);
    head(&payload, UINT, 2394u);
    head(&payload, NINT, 0u);
    head(&payload, UINT, 2395u);
    head(&payload, UINT, 0x3000u);
    head(&payload, UINT, 265u);
    text(&payload, "tag:example.com,2023:profile");
    components(&payload, c, n);
    envelope(w, &payload);
}

static tfw_status_t read_copy(const uint8_t *p, size_t n)
{
    uint8_t *copy = malloc(n != 0u ? n : 1u);
    tfw_status_t st;

    TEST_ASSERT_NOT_NULL(copy);
    memcpy(copy, p, n);
    memset(&got, 0xEE, sizeof got);
    st = tfw_dice_boot_record_read(copy, n, &got);
    free(copy);
    return st;
}

static void assert_refused(const uint8_t *p, size_t n)
{
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, read_copy(p, n));
    TEST_ASSERT_EACH_EQUAL_UINT8(0, got.secure, HASH_LEN);
    TEST_ASSERT_EACH_EQUAL_UINT8(0, got.non_secure, HASH_LEN);
}

static void assert_components_refused(const component_t *c, size_t n)
{
    buf_t w;

    token(&w, c, n);
    assert_refused(w.b, w.n);
}

static void assert_both_read(const buf_t *w)
{
    TEST_ASSERT_EQUAL(TFW_OK, read_copy(w->b, w->n));
    TEST_ASSERT_EQUAL_MEMORY(secure_hash, got.secure, HASH_LEN);
    TEST_ASSERT_EQUAL_MEMORY(non_secure_hash, got.non_secure, HASH_LEN);
}

/* The names and the algorithm are literals here: they are TF-M's, so a
 * changed define fails. */
#define SPE  { "SPE", secure_hash, HASH_LEN, "SHA256" }
#define NSPE { "NSPE", non_secure_hash, HASH_LEN, "SHA256" }

/* The token of both images, its payload written by the caller. */
static void payload_of(buf_t *payload, uint32_t claims)
{
    const component_t both[] = { SPE, NSPE };

    payload->n = 0;
    head(payload, MAP, claims);
    components(payload, both, 2u);
}

static void test_the_secure_and_non_secure_measurements_are_read_by_component(void)
{
    const component_t order[]   = { SPE, NSPE };
    const component_t swapped[] = { NSPE, SPE };
    const component_t third[]   = { SPE, { "OTHER", secure_hash, HASH_LEN, "SHA256" }, NSPE };
    buf_t w;

    token(&w, order, 2u);
    assert_both_read(&w);
    token(&w, swapped, 2u);
    assert_both_read(&w);
    token(&w, third, 3u);
    assert_both_read(&w);
}

/* A claim the reader does not need is skipped, before or after the
 * components, whatever it holds. */
static void test_a_claim_of_any_type_is_skipped(void)
{
    static const uint8_t value[] = {
        0x84,                                           /* an array of four */
        0xA1, 0x61, 'k', 0x81, 0x81, 0x40,              /* a map: text to a nested array */
        0xC1, 0x1B, 0, 0, 0, 1, 0, 0, 0, 0,             /* a tagged 64-bit integer */
        0xFB, 0x3F, 0xF0, 0, 0, 0, 0, 0, 0,             /* a double */
        0xF6,                                           /* null */
    };
    buf_t payload;
    buf_t w;

    payload_of(&payload, 2u);
    head(&payload, NINT, 75000u - 65536u);
    put(&payload, value, sizeof value);
    envelope(&w, &payload);
    assert_both_read(&w);

    /* The positive label with the claim's own argument is another label, and
     * so is 2399, the components' claim of the profile this build does not use. */
    payload_of(&payload, 3u);
    head(&payload, UINT, SW_COMPONENTS);
    head(&payload, UINT, 0u);
    head(&payload, UINT, 2399u);
    head(&payload, UINT, 0u);
    envelope(&w, &payload);
    assert_both_read(&w);
}

/* TF-M's labels are integers. */
static void test_a_text_label_is_refused(void)
{
    buf_t payload;
    buf_t w;

    payload_of(&payload, 2u);
    text(&payload, "");
    head(&payload, UINT, 0u);
    envelope(&w, &payload);
    assert_refused(w.b, w.n);
}

static void test_a_truncated_token_is_refused(void)
{
    const component_t both[] = { SPE, NSPE };
    buf_t w;

    token(&w, both, 2u);
    for (size_t n = 0; n < w.n; n++) {
        assert_refused(w.b, n);
    }
    assert_both_read(&w);
}

/* The envelope is whole and the map inside it is cut at every length. */
static void test_a_truncated_payload_is_refused(void)
{
    buf_t payload;
    buf_t w;

    payload_of(&payload, 1u);
    TEST_ASSERT_GREATER_THAN(0u, payload.n);
    while (payload.n > 0u) {
        payload.n--;
        envelope(&w, &payload);
        assert_refused(w.b, w.n);
    }
}

static void test_a_byte_after_the_token_or_its_payload_is_refused(void)
{
    buf_t payload;
    buf_t w;

    payload_of(&payload, 1u);
    envelope(&w, &payload);
    assert_both_read(&w);
    put_byte(&w, 0);
    assert_refused(w.b, w.n);

    put_byte(&payload, 0);
    envelope(&w, &payload);
    assert_refused(w.b, w.n);
}

static void test_a_missing_or_repeated_component_is_refused(void)
{
    const component_t one_s[]   = { SPE };
    const component_t one_ns[]  = { NSPE };
    const component_t twice_s[] = { SPE, NSPE, SPE };
    const component_t twice_n[] = { NSPE, SPE, NSPE };
    const component_t unnamed[] = { SPE, NSPE, { NULL, secure_hash, HASH_LEN, "SHA256" } };
    const component_t no_hash[] = { SPE, NSPE, { "OTHER", NULL, 0u, "SHA256" } };
    const component_t no_alg[]  = { SPE, NSPE, { "OTHER", secure_hash, HASH_LEN, NULL } };
    const component_t prefix[]  = { SPE, { "NSP", non_secure_hash, HASH_LEN, "SHA256" } };
    const component_t longer[]  = { SPE, { "NSPE2", non_secure_hash, HASH_LEN, "SHA256" } };

    assert_components_refused(NULL, 0u);
    assert_components_refused(one_s, 1u);
    assert_components_refused(one_ns, 1u);
    assert_components_refused(twice_s, 3u);
    assert_components_refused(twice_n, 3u);
    assert_components_refused(unnamed, 3u);
    assert_components_refused(no_hash, 3u);
    assert_components_refused(no_alg, 3u);
    assert_components_refused(prefix, 2u);
    assert_components_refused(longer, 2u);
}

/* No components claim, two of them, and one that is not an array. */
static void test_a_missing_or_repeated_components_claim_is_refused(void)
{
    const component_t both[] = { SPE, NSPE };
    buf_t payload = { .n = 0 };
    buf_t w;

    head(&payload, MAP, 0u);
    envelope(&w, &payload);
    assert_refused(w.b, w.n);

    payload_of(&payload, 2u);
    components(&payload, both, 2u);
    envelope(&w, &payload);
    assert_refused(w.b, w.n);

    /* Empty the second time: only the repeat is wrong. */
    payload_of(&payload, 2u);
    components(&payload, NULL, 0u);
    envelope(&w, &payload);
    assert_refused(w.b, w.n);

    payload.n = 0;
    head(&payload, MAP, 1u);
    head(&payload, NINT, SW_COMPONENTS);
    head(&payload, MAP, 2u);
    component(&payload, &both[0]);
    component(&payload, &both[1]);
    envelope(&w, &payload);
    assert_refused(w.b, w.n);
}

static void test_another_algorithm_or_length_is_refused(void)
{
    static const char *const algorithms[] = { "SHA384", "SHA25", "SHA2566", "sha-256", "", NULL };
    static const size_t      lengths[]    = { HASH_LEN - 1u, HASH_LEN + 1u, 1u, 0u };

    for (size_t i = 0; i < sizeof algorithms / sizeof algorithms[0]; i++) {
        const component_t c[] = { SPE, { "NSPE", non_secure_hash, HASH_LEN, algorithms[i] } };

        assert_components_refused(c, 2u);
    }
    for (size_t i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        const component_t c[] = { { "SPE", secure_hash, lengths[i], "SHA256" }, NSPE };

        assert_components_refused(c, 2u);
    }
}

/* One component's map with a label twice, or a value of another type. */
static void test_a_component_of_another_shape_is_refused(void)
{
    /* A component's members: their labels, types and values. */
    static const struct { uint32_t label; unsigned major; size_t len; } member[] = {
        { 1u, TSTR, 3u }, { 2u, BSTR, HASH_LEN }, { 6u, TSTR, 6u },
    };
    const void *const value[] = { "SPE", secure_hash, "SHA256" };
    const component_t ns = NSPE;
    buf_t payload;
    buf_t w;

    /* odd is the member that is wrong: none for 3. */
    for (size_t odd = 0; odd <= 3u; odd++) {
        for (unsigned twice = 0; twice <= 1u; twice++) {
            payload.n = 0;
            head(&payload, MAP, 1u);
            head(&payload, NINT, SW_COMPONENTS);
            head(&payload, ARRAY, 2u);
            component(&payload, &ns);
            head(&payload, MAP, twice != 0u && odd < 3u ? 4u : 3u);
            for (size_t i = 0; i < 3u; i++) {
                unsigned major = member[i].major;

                for (unsigned k = 0; k <= (i == odd ? twice : 0u); k++) {
                    head(&payload, UINT, member[i].label);
                    /* The other string type, unless the member stands twice. */
                    head(&payload, i == odd && twice == 0u ? BSTR + TSTR - major : major, (uint32_t)member[i].len);
                    put(&payload, value[i], member[i].len);
                }
            }
            envelope(&w, &payload);
            if (odd == 3u) {
                assert_both_read(&w);
            } else {
                assert_refused(w.b, w.n);
            }
        }
    }

    /* A component that is an array, not a map. */
    payload.n = 0;
    head(&payload, MAP, 1u);
    head(&payload, NINT, SW_COMPONENTS);
    head(&payload, ARRAY, 3u);
    component(&payload, &ns);
    component(&payload, &(component_t)SPE);
    head(&payload, ARRAY, 0u);
    envelope(&w, &payload);
    assert_refused(w.b, w.n);
}

/* The envelope: COSE_Sign1 with its tag, and nothing else. */
static void test_another_envelope_is_refused(void)
{
    /* The first bytes: tag 18, an array of four, the protected header's byte
     * string of three, its three bytes, and an empty map. */
    static const struct { size_t at; uint8_t value; } edits[] = {
        { 0, 0xD1 },    /* COSE_Mac0's tag, 17 */
        { 0, 0x92 },    /* an array of 18 where the tag stood */
        { 1, 0x83 }, { 1, 0x85 }, { 1, 0xA4 },
        { 2, 0x63 },    /* the protected header as text */
        { 6, 0x80 },    /* the unprotected header as an array */
        { 7, 0x78 },    /* the payload as text */
    };
    buf_t payload;
    buf_t w;

    payload_of(&payload, 1u);
    envelope(&w, &payload);
    TEST_ASSERT_EQUAL_HEX8(0xA0, w.b[6]);
    TEST_ASSERT_EQUAL_HEX8(0x58, w.b[7]);
    for (size_t i = 0; i < sizeof edits / sizeof edits[0]; i++) {
        buf_t bad = w;

        bad.b[edits[i].at] = edits[i].value;
        assert_refused(bad.b, bad.n);
    }
    /* The tag left out. */
    assert_refused(&w.b[1], w.n - 1u);
    /* The signature as text: its head is 64 bytes and two before the end. */
    TEST_ASSERT_EQUAL_HEX8(0x58, w.b[w.n - 66u]);
    w.b[w.n - 66u] = 0x78;
    assert_refused(w.b, w.n);
    /* No token at all. */
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, tfw_dice_boot_record_read(NULL, 0u, &got));
}

/* A length or a count near the integers' ends, an indefinite length, and a
 * value nested as deep as the token is long. None is followed past the token. */
static void test_a_length_the_token_does_not_hold_is_refused(void)
{
    static const uint8_t majors[] = { BSTR, TSTR, ARRAY, MAP };
    static const uint8_t args[][9] = {
        { 27, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
        { 27, 0x80, 0, 0, 0, 0, 0, 0, 0 },
        { 27, 0, 0, 0, 1, 0, 0, 0, 0 },
        { 26, 0xFF, 0xFF, 0xFF, 0xFF },
        { 26, 0x80, 0, 0, 0 },
        { 25, 0xFF, 0xFF },
        { 31 }, { 28 }, { 29 }, { 30 },
    };
    static const size_t args_len[] = { 9, 9, 9, 5, 5, 3, 1, 1, 1, 1 };
    buf_t payload;
    buf_t w;

    for (size_t m = 0; m < sizeof majors; m++) {
        for (size_t a = 0; a < sizeof args_len / sizeof args_len[0]; a++) {
            uint8_t item[9];

            memcpy(item, args[a], sizeof item);
            item[0] = (uint8_t)(item[0] | majors[m] << 5);
            /* As a claim the reader skips. */
            payload_of(&payload, 2u);
            head(&payload, UINT, 10u);
            put(&payload, item, args_len[a]);
            envelope(&w, &payload);
            assert_refused(w.b, w.n);
            /* As the map itself. */
            payload.n = 0;
            put(&payload, item, args_len[a]);
            envelope(&w, &payload);
            assert_refused(w.b, w.n);
            /* As the token. */
            assert_refused(item, args_len[a]);
        }
    }
    /* 28 to 31 name no length. As many bytes follow as the row of lengths
     * would give them, so a reader that takes them as one goes on. */
    for (unsigned info = 28u; info <= 31u; info++) {
        static const uint8_t filler[128];

        payload_of(&payload, 2u);
        head(&payload, UINT, 10u);
        put_byte(&payload, info);
        put(&payload, filler, (size_t)1u << (info - 24u));
        envelope(&w, &payload);
        assert_refused(w.b, w.n);
    }
    /* Arrays of one inside each other: whole, then without the innermost. */
    payload_of(&payload, 2u);
    head(&payload, UINT, 10u);
    while (payload.n < 700u) {
        head(&payload, ARRAY, 1u);
    }
    envelope(&w, &payload);
    assert_refused(w.b, w.n);
    head(&payload, UINT, 0u);
    envelope(&w, &payload);
    assert_both_read(&w);
}

/* Every byte of a good token set to each value: the read ends, stays inside
 * the token (the sanitizers), and gives hashes only with TFW_OK. */
static void test_a_changed_byte_never_leaves_half_an_answer(void)
{
    static const uint8_t zero[HASH_LEN];
    const component_t both[] = { SPE, NSPE };
    buf_t w;

    token(&w, both, 2u);
    for (size_t at = 0; at < w.n; at++) {
        for (unsigned v = 0; v < 256u; v++) {
            buf_t bad = w;
            tfw_status_t st;

            bad.b[at] = (uint8_t)v;
            st = read_copy(bad.b, bad.n);
            if (st != TFW_OK) {
                TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, st);
                TEST_ASSERT_EQUAL_MEMORY(zero, got.secure, HASH_LEN);
                TEST_ASSERT_EQUAL_MEMORY(zero, got.non_secure, HASH_LEN);
            }
        }
    }
}

/* ---- the partition's call -------------------------------------------------- */

/* What the attestation service writes and answers, and what it was asked. */
static struct {
    buf_t        reply;
    psa_status_t status;
    size_t       token_size;
    unsigned     calls;
    size_t       challenge_size;
    uint8_t     *buf;
    size_t       buf_size;
} service;

psa_status_t psa_initial_attest_get_token(const uint8_t *auth_challenge, size_t challenge_size,
                                          uint8_t *token_buf, size_t token_buf_size,
                                          size_t *token_size)
{
    TEST_ASSERT_NOT_NULL(auth_challenge);
    TEST_ASSERT_LESS_OR_EQUAL(token_buf_size, service.reply.n);
    service.calls++;
    service.challenge_size = challenge_size;
    service.buf            = token_buf;
    service.buf_size       = token_buf_size;
    memcpy(token_buf, service.reply.b, service.reply.n);
    *token_size = service.token_size;
    return service.status;
}

/* The service hands over both images' token. */
static void service_ready(void)
{
    const component_t both[] = { SPE, NSPE };

    memset(&service, 0, sizeof service);
    token(&service.reply, both, 2u);
    service.token_size = service.reply.n;
    service.status     = PSA_SUCCESS;
}

/* Asks once, wants the status st and both hashes, and finds nothing left of the
 * token. */
static void assert_hashes(tfw_status_t st, const uint8_t secure[HASH_LEN],
                          const uint8_t non_secure[HASH_LEN])
{
    memset(&got, 0xEE, sizeof got);
    TEST_ASSERT_EQUAL(st, tfw_dice_boot_record_hashes(&got));
    TEST_ASSERT_EQUAL_MEMORY(secure, got.secure, HASH_LEN);
    TEST_ASSERT_EQUAL_MEMORY(non_secure, got.non_secure, HASH_LEN);
    TEST_ASSERT_EQUAL_UINT(1u, service.calls);
    TEST_ASSERT_EACH_EQUAL_UINT8(0, service.buf, service.buf_size);
}

static void test_both_images_hashes_come_from_one_token(void)
{
    service_ready();
    assert_hashes(TFW_OK, secure_hash, non_secure_hash);
    /* One of the three challenge sizes the service takes, and the size of its
     * longest token. */
    TEST_ASSERT_EQUAL_UINT(32u, service.challenge_size);
    TEST_ASSERT_EQUAL_UINT(0x250u, service.buf_size);
}

/* A whole token beside an error is not read. */
static void test_no_token_is_refused_with_zero_hashes(void)
{
    static const uint8_t zero[HASH_LEN];

    service_ready();
    service.status = PSA_ERROR_DOES_NOT_EXIST;
    assert_hashes(TFW_ERR_BAD_STATE, zero, zero);

    service_ready();
    service.reply.n = service.token_size = 0u;
    assert_hashes(TFW_ERR_BAD_STATE, zero, zero);
}

static void test_a_refused_token_gives_zero_hashes(void)
{
    static const uint8_t zero[HASH_LEN];
    const component_t    one[] = { SPE };

    service_ready();
    service.token_size--;
    assert_hashes(TFW_ERR_BAD_STATE, zero, zero);

    /* A size past the buffer is not followed: the payload's length, 0x248,
     * puts the signature after the buffer's end. */
    service_ready();
    service.reply.b[7] = 0x59u;
    service.reply.b[8] = 0x02u;
    service.reply.b[9] = 0x48u;
    service.token_size = 0x300u;
    assert_hashes(TFW_ERR_BAD_STATE, zero, zero);
    service_ready();
    service.token_size = SIZE_MAX;
    assert_hashes(TFW_ERR_BAD_STATE, zero, zero);

    service_ready();
    token(&service.reply, one, 1u);
    service.token_size = service.reply.n;
    assert_hashes(TFW_ERR_BAD_STATE, zero, zero);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_secure_and_non_secure_measurements_are_read_by_component);
    RUN_TEST(test_a_claim_of_any_type_is_skipped);
    RUN_TEST(test_a_text_label_is_refused);
    RUN_TEST(test_a_truncated_token_is_refused);
    RUN_TEST(test_a_truncated_payload_is_refused);
    RUN_TEST(test_a_byte_after_the_token_or_its_payload_is_refused);
    RUN_TEST(test_a_missing_or_repeated_component_is_refused);
    RUN_TEST(test_a_missing_or_repeated_components_claim_is_refused);
    RUN_TEST(test_another_algorithm_or_length_is_refused);
    RUN_TEST(test_a_component_of_another_shape_is_refused);
    RUN_TEST(test_another_envelope_is_refused);
    RUN_TEST(test_a_length_the_token_does_not_hold_is_refused);
    RUN_TEST(test_a_changed_byte_never_leaves_half_an_answer);
    RUN_TEST(test_both_images_hashes_come_from_one_token);
    RUN_TEST(test_no_token_is_refused_with_zero_hashes);
    RUN_TEST(test_a_refused_token_gives_zero_hashes);
    return UNITY_END();
}
