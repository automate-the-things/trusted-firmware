/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The signature class of a hybrid board: the ES256 block a classical board
 * reads, then one block of the board's post-quantum algorithm, each over the
 * wrapper's one SUIT_Digest (draft-ietf-suit-manifest-38 section 8.3). Both
 * verify or nothing reads: the second here, the first in the reader, as on a
 * classical board. One block, three, the two the other way round and the same
 * algorithm twice are all refused. In place of src/core/suit_sig_classical.c,
 * by file selection.
 */
#include <string.h>

#include "suit.h"
#include "suit_cbor.h"
#include "tfw/config.h"
#include "tfw/crypto.h"

typedef tfw_suit_cur_t cur_t;

/* The wrapper's first two members, their heads included: 149 bytes with the
 * longest key id. */
#define FIRST_MAX  192u

/* The protected header is {1: alg}, and an algorithm of this range is CBOR's
 * 0x38 and one byte. */
_Static_assert(TFW_SUIT_PQ_ALG <= -25 && TFW_SUIT_PQ_ALG >= -256,
               "a hybrid board states its post-quantum COSE algorithm");
static const uint8_t es256_prot[3] = { 0xA1u, 0x01u, 0x26u };   /* {1: -7} */
static const uint8_t pq_prot[4]    = { 0xA1u, 0x01u, 0x38u, (uint8_t)(-1 - (TFW_SUIT_PQ_ALG)) };

/* The longest envelope this class reads, counted from its encoding: a key id
 * of the longest length in both blocks, the board's longest second signature,
 * the longest component identifier, and a sequence number and an image size of
 * four bytes. A byte or head of one byte counts as 1. */
#define BSTR(n)         ((n) + ((n) < 24u ? 1u : (n) < 256u ? 2u : 3u))
#define UINT32_LONGEST  5u
#define SUIT_DIGEST     (1u + 1u + BSTR(TFW_SHA256_LEN))               /* [-16, h] */
#define SIGN1(prot, n)  (1u + 1u + BSTR(sizeof(prot)) + \
                         1u + 1u + BSTR(TFW_SUIT_KID_MAX) + 1u + BSTR(n))  /* 18([prot, {4: kid}, nil, sig]) */
#define AUTH            (1u + BSTR(SUIT_DIGEST) + BSTR(SIGN1(es256_prot, TFW_SIG_LEN)) + \
                         BSTR(SIGN1(pq_prot, TFW_SUIT_PQ_SIG_MAX)))
#define SHARED          (1u + 1u + 1u + 1u + BSTR(16u) + 1u + BSTR(16u) + \
                         1u + BSTR(SUIT_DIGEST) + 1u + UINT32_LONGEST)  /* [20, {1: vendor, 2: class, 3: digest, 14: size}] */
#define COMPONENT       (1u + TFW_SUIT_COMPONENT_PARTS_MAX * BSTR(TFW_SUIT_COMPONENT_PART_MAX))  /* [part, ...] */
#define COMMON          (1u + 1u + 1u + COMPONENT + 1u + BSTR(SHARED))  /* {2: [component], 4: shared} */
#define MANIFEST        (1u + 1u + 1u + 1u + UINT32_LONGEST + 1u + BSTR(COMMON))  /* {1: 1, 2: seq, 3: common} */
#define ENVELOPE        (2u + 1u + 1u + BSTR(AUTH) + 1u + BSTR(MANIFEST))   /* 107({2: auth, 3: manifest}) */

/* TFW_SUIT_ENVELOPE_LIMIT sizes the buffers from the wire to the stream: a
 * board whose signature is longer than it allows raises the limit first. */
_Static_assert(ENVELOPE <= TFW_SUIT_ENVELOPE_LIMIT,
               "the longest envelope of this board's TFW_SUIT_PQ_SIG_MAX fits TFW_SUIT_ENVELOPE_LIMIT");

/* The head of a COSE_Sign1_Tagged whose protected header is `prot`, and `c`
 * moves past both. A header of another length is another algorithm. */
static tfw_status_t sign1_of(cur_t *c, const uint8_t *prot, uint8_t prot_len)
{
    cur_t        s;
    tfw_status_t st = tfw_suit_expect(c, TFW_SUIT_MT_TAG, TFW_SUIT_TAG_COSE_SIGN1);

    if (st == TFW_OK) st = tfw_suit_expect(c, TFW_SUIT_MT_ARRAY, 4u);
    if (st == TFW_OK) st = tfw_suit_string(c, TFW_SUIT_MT_BSTR, TFW_SUIT_ENVELOPE_MAX, &s);
    if (st == TFW_OK && (s.n != prot_len || memcmp(s.p, prot, prot_len) != 0)) {
        st = TFW_ERR_UNSUPPORTED;
    }
    return st;
}

/* The second block: the board's algorithm, nothing or a key id in the
 * unprotected header, a detached payload, and the signature `sig` spans. */
static tfw_status_t pq_block(cur_t c, cur_t *sig)
{
    cur_t        kid;
    uint8_t      m;
    uint32_t     v;
    tfw_status_t st = sign1_of(&c, pq_prot, sizeof pq_prot);

    if (st == TFW_OK) st = tfw_suit_head(&c, &m, &v);
    if (st == TFW_OK && (m != TFW_SUIT_MT_MAP || v > 1u)) {
        st = TFW_ERR_UNSUPPORTED;
    }
    if (st == TFW_OK && v == 1u) {
        st = tfw_suit_expect(&c, TFW_SUIT_MT_UINT, 4u);
        if (st == TFW_OK) st = tfw_suit_string(&c, TFW_SUIT_MT_BSTR, TFW_SUIT_KID_MAX, &kid);
    }
    if (st == TFW_OK) st = tfw_suit_expect(&c, TFW_SUIT_MT_SIMPLE, TFW_SUIT_SIMPLE_NIL);
    if (st == TFW_OK) st = tfw_suit_string(&c, TFW_SUIT_MT_BSTR, TFW_SUIT_PQ_SIG_MAX, sig);
    if (st == TFW_OK) st = tfw_suit_done(&c);
    return st;
}

/* The digest and the ES256 block, as a classical board reads them: the first
 * two members of the wrapper, behind the head of an array of two. */
static tfw_status_t es256_block(const cur_t *first, const cur_t *wrapped,
                                uint8_t tbs_hash[TFW_SHA256_LEN], uint8_t sig[TFW_SIG_LEN])
{
    uint8_t two[1u + FIRST_MAX];
    cur_t   auth;

    if (first->n > FIRST_MAX) {
        return TFW_ERR_RANGE;
    }
    two[0] = 0x82u;
    memcpy(&two[1], first->p, first->n);
    auth.p = two;
    auth.n = (uint16_t)(1u + first->n);

    return tfw_suit_auth(auth, wrapped, tbs_hash, sig);
}

/* The post-quantum signature, over Sig_structure ["Signature1", {1: alg}, h'',
 * digest]. */
static tfw_status_t verify_pq(const cur_t *dg, const cur_t *sig)
{
    static const uint8_t prefix[12] = {
        0x84u, 0x6Au, 'S', 'i', 'g', 'n', 'a', 't', 'u', 'r', 'e', '1'
    };
    uint8_t  tbs[sizeof prefix + 1u + sizeof pq_prot + 3u + TFW_SUIT_DIGEST_MAX];
    uint16_t n = sizeof prefix;

    memcpy(tbs, prefix, sizeof prefix);
    tbs[n++] = (uint8_t)(0x40u + sizeof pq_prot);
    memcpy(&tbs[n], pq_prot, sizeof pq_prot);
    n = (uint16_t)(n + sizeof pq_prot);
    tbs[n++] = 0x40u;
    /* tfw_suit_auth accepted the digest, so it is 36 to TFW_SUIT_DIGEST_MAX
     * bytes and its bstr head is 0x58 and one length byte. */
    tbs[n++] = 0x58u;
    tbs[n++] = (uint8_t)dg->n;
    memcpy(&tbs[n], dg->p, dg->n);
    n = (uint16_t)(n + dg->n);

    return tfw_crypto_verify_image_pq(tbs, n, sig->p, sig->n);
}

tfw_status_t tfw_suit_image_auth(cur_t auth, const cur_t *wrapped,
                                 uint8_t tbs_hash[TFW_SHA256_LEN], uint8_t sig[TFW_SIG_LEN])
{
    cur_t        dg;
    cur_t        first;
    cur_t        es256;
    cur_t        pq;
    cur_t        pq_sig;
    tfw_status_t st = tfw_suit_expect(&auth, TFW_SUIT_MT_ARRAY, 3u);

    first.p = auth.p;
    if (st == TFW_OK) st = tfw_suit_string(&auth, TFW_SUIT_MT_BSTR, TFW_SUIT_DIGEST_MAX, &dg);
    if (st == TFW_OK) st = tfw_suit_string(&auth, TFW_SUIT_MT_BSTR, TFW_SUIT_ENVELOPE_MAX, &es256);
    first.n = (uint16_t)(auth.p - first.p);
    if (st == TFW_OK) st = tfw_suit_string(&auth, TFW_SUIT_MT_BSTR, TFW_SUIT_ENVELOPE_MAX, &pq);
    if (st == TFW_OK) st = tfw_suit_done(&auth);
    /* Which algorithms, and in which order, before any signature is checked. */
    if (st == TFW_OK) st = sign1_of(&es256, es256_prot, sizeof es256_prot);
    if (st == TFW_OK) st = pq_block(pq, &pq_sig);
    if (st == TFW_OK) st = es256_block(&first, wrapped, tbs_hash, sig);
    if (st == TFW_OK) st = verify_pq(&dg, &pq_sig);
    return st;
}
