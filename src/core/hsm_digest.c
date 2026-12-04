/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * A6, the record as evidence (#283): go-xkms's security-event Claims-Set and
 * its SHA-256 Detached Submodule Digest (hsm_digest.h gives the byte source).
 * The record is read twice, once to size the Claims-Set and once to write
 * it, so a short buffer is refused before a byte of it is written.
 */

#include <stddef.h>

#include "hsm_digest.h"
#include "hsm_record.h"
#include "hsm_store.h"
#include "../crypto/sha256.h"

#define MAJOR_UINT 0x00u
#define MAJOR_NINT 0x20u
#define MAJOR_ARR  0x80u
#define MAJOR_MAP  0xA0u

/* -71765 is major type 1 over -1 - (-71765) = 71764 (claims.go ClaimKey). */
#define CLAIM_KEY_NINT 71764u

typedef struct {
    uint8_t *out; /* NULL: count only */
    uint16_t cap;
    uint16_t n;
} writer_t;

static void put_byte(writer_t *w, uint8_t b)
{
    if (w->out != NULL && w->n < w->cap) {
        w->out[w->n] = b;
    }
    w->n++;
}

/* A head in its shortest form (RFC 8949 section 4.2.1), big-endian. */
static void put_uint(writer_t *w, uint8_t major, uint32_t v)
{
    if (v < 24u) {
        put_byte(w, (uint8_t)(major | v));
    } else if (v <= 0xFFu) {
        put_byte(w, (uint8_t)(major | 0x18u));
        put_byte(w, (uint8_t)v);
    } else if (v <= 0xFFFFu) {
        put_byte(w, (uint8_t)(major | 0x19u));
        put_byte(w, (uint8_t)(v >> 8));
        put_byte(w, (uint8_t)v);
    } else {
        put_byte(w, (uint8_t)(major | 0x1Au));
        put_byte(w, (uint8_t)(v >> 24));
        put_byte(w, (uint8_t)(v >> 16));
        put_byte(w, (uint8_t)(v >> 8));
        put_byte(w, (uint8_t)v);
    }
}

static void put_pair(writer_t *w, uint8_t key, uint32_t v)
{
    put_uint(w, MAJOR_UINT, key);
    put_uint(w, MAJOR_UINT, v);
}

static tfw_status_t emit(writer_t *w)
{
    tfw_hsm_store_head_t head;
    uint8_t              count;
    uint16_t             dropped;
    tfw_hsm_entry_t      e;
    /* An unreadable head is an error, never the empty record's evidence. */
    tfw_status_t         st = tfw_hsm_store_head_get(&head);

    if (st != TFW_OK) {
        return st;
    }
    /* The same clamp as hsm_record.c's kept(). */
    count   = head.n < TFW_HSM_RECORD_MAX ? head.n : (uint8_t)TFW_HSM_RECORD_MAX;
    dropped = head.dropped;
    put_uint(w, MAJOR_MAP, 1u);
    put_uint(w, MAJOR_NINT, CLAIM_KEY_NINT);
    put_uint(w, MAJOR_MAP, 3u);
    put_pair(w, 1u, count);
    put_pair(w, 2u, dropped);
    put_uint(w, MAJOR_UINT, 3u);
    put_uint(w, MAJOR_ARR, count);
    for (uint8_t i = 0u; i < count; i++) {
        st = tfw_hsm_record_read(i, &e);
        if (st != TFW_OK) {
            return st;
        }
        put_uint(w, MAJOR_MAP, 4u);
        put_pair(w, 1u, e.at);
        put_pair(w, 2u, e.kind);
        put_pair(w, 3u, e.what);
        put_pair(w, 4u, e.result);
    }
    return TFW_OK;
}

tfw_status_t tfw_hsm_claims_encode(uint8_t *out, uint16_t cap, uint16_t *len)
{
    writer_t     w = { NULL, 0u, 0u };
    tfw_status_t st = emit(&w);

    if (st != TFW_OK) {
        return st;
    }
    if (w.n > cap || out == NULL) {
        return TFW_ERR_RANGE;
    }
    uint16_t need = w.n;

    w.out = out;
    w.cap = need;
    w.n = 0u;
    st = emit(&w);
    if (st != TFW_OK) {
        return st;
    }
    if (w.n != need) {
        /* The record changed between the passes; what `out` holds is unknown. */
        return TFW_ERR_RANGE;
    }
    *len = w.n;
    return TFW_OK;
}

tfw_status_t tfw_hsm_claims_dsd(uint8_t out[TFW_HSM_DSD_LEN])
{
    uint8_t      claims[TFW_HSM_CLAIMS_MAX];
    uint16_t     n = 0u;
    tfw_sha256_t c;
    tfw_status_t st = tfw_hsm_claims_encode(claims, sizeof claims, &n);

    if (st != TFW_OK) {
        return st;
    }
    tfw_sha256_init(&c);
    tfw_sha256_update(&c, claims, n);
    out[0] = MAJOR_ARR | 2u;     /* [alg, digest] (digest.go DetachedDigest) */
    out[1] = MAJOR_NINT | 15u;   /* -16, COSE SHA-256 */
    out[2] = 0x40u | 0x18u;      /* bstr, one-byte length */
    out[3] = 32u;
    tfw_sha256_final(&c, &out[4]);
    return TFW_OK;
}
