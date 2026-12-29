/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The non-secure client of the DICE partition:
 * the wire commands ATTEST, ATTEST_CERT and ATTEST_CSR answered through
 * psa_call to the partition's one stateless service (include/tfw/dice_psa.h).
 *
 * The replies keep the bytes of src/caps/attest.c, alias.c and csr.c: the
 * same paging, the same refusals of a page with nothing behind it. What the
 * client keeps between calls is public: the last 164-byte evidence frame
 * (served by page, as attest.c serves it) and the last certificate nonce (a
 * page request re-sends it with the page's window; the core mints the same
 * certificate for the same nonce).
 *
 * A reply status from the partition is the core's tfw_status_t when it is
 * positive and passes to the wire unchanged; a PSA framework error (negative)
 * is TFW_ERR_CRYPTO, the provider failing the operation.
 */
#include <string.h>
#include "dice_client_psa.h"
#include "psa/client.h"
#include "psa_manifest/sid.h"
#include "tfw/dice_psa.h"
#include "tfw/protocol.h"
#include "../core/secure_zero.h"

/* The client's buffers are sized by protocol.h and the partition's by
 * dice_psa.h: a change to one without the other is a compile error, not a
 * refused or truncated call on the device. */
_Static_assert(TFW_ATTEST_LEN == TFW_DICE_PSA_ATTEST_OUT0,
               "TFW_ATTEST_LEN is TFW_DICE_PSA_ATTEST_OUT0 (the evidence buffer)");
_Static_assert(TFW_ATTEST_NONCE_LEN == TFW_DICE_PSA_ATTEST_IN0,
               "TFW_ATTEST_NONCE_LEN is TFW_DICE_PSA_ATTEST_IN0 (the attest challenge)");
_Static_assert(TFW_ALIAS_NONCE_LEN == TFW_DICE_PSA_ALIAS_CERT_IN0,
               "TFW_ALIAS_NONCE_LEN is TFW_DICE_PSA_ALIAS_CERT_IN0 (the alias-cert nonce)");
_Static_assert(TFW_DICE_PSA_ALIAS_CERT_IN1 == 3u,
               "TFW_DICE_PSA_ALIAS_CERT_IN1 is 3, the client's win[0..2]");
_Static_assert(TFW_DICE_PSA_ALIAS_CERT_OUT0 == 3u,
               "TFW_DICE_PSA_ALIAS_CERT_OUT0 is 3, the client's head[0..2]");
_Static_assert(TFW_ALIAS_PAGE <= TFW_DICE_PSA_PAGE_MAX,
               "TFW_ALIAS_PAGE fits TFW_DICE_PSA_PAGE_MAX (win[2] is one byte)");
_Static_assert(TFW_ALIAS_NONCE_LEN == TFW_DICE_PSA_CSR_IN0,
               "TFW_ALIAS_NONCE_LEN is TFW_DICE_PSA_CSR_IN0 (the CSR challenge)");
_Static_assert(TFW_DICE_PSA_CSR_OUT0 <= 0xFFu,
               "TFW_DICE_PSA_CSR_OUT0 fits the uint8_t the CSR signature is written with");

static uint8_t s_evidence[TFW_ATTEST_LEN];
static uint8_t s_have_evidence;
static uint8_t s_nonce[TFW_ALIAS_NONCE_LEN];
static uint8_t s_have_nonce;

tfw_crypto_tier_t tfw_dice_client_tier(void)
{
    return TFW_CRYPTO_TRUSTZONE;
}

void tfw_dice_client_reset(void)
{
    memset(s_evidence, 0, sizeof s_evidence);
    memset(s_nonce, 0, sizeof s_nonce);
    s_have_evidence = 0u;
    s_have_nonce    = 0u;
}

/* One call to the partition; the PSA status mapped onto the wire's. */
static tfw_status_t call(int32_t type, const psa_invec *in, size_t in_len,
                         psa_outvec *out, size_t out_len)
{
    psa_status_t st = psa_call((psa_handle_t)TFW_DICE_SERVICE_HANDLE, type,
                               in, in_len, out, out_len);

    if (st == PSA_SUCCESS) {
        return TFW_OK;
    }
    if (st > 0 && st <= 0xFF) {
        return (tfw_status_t)st;
    }
    return TFW_ERR_CRYPTO;
}

tfw_status_t tfw_dice_client_attest_cmd(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t  n = tfw_reader_remaining(r);
    uint8_t  page;
    uint16_t off;
    uint8_t  len;

    if (n == TFW_ATTEST_NONCE_LEN) {
        const uint8_t *nonce = tfw_read_blob(r, TFW_ATTEST_NONCE_LEN);
        psa_invec      in[1];
        psa_outvec     out[1];
        tfw_status_t   st;

        if (!nonce) {
            return TFW_ERR_BAD_ARGC;
        }
        s_have_evidence = 0u;
        in[0].base  = nonce;
        in[0].len   = TFW_DICE_PSA_ATTEST_IN0;
        out[0].base = s_evidence;
        out[0].len  = sizeof s_evidence;
        st = call(TFW_DICE_PSA_ATTEST, in, 1u, out, 1u);
        if (st != TFW_OK) {
            return st;
        }
        if (out[0].len != TFW_ATTEST_LEN) {
            tfw_secure_zero(s_evidence, sizeof s_evidence);
            return TFW_ERR_CRYPTO;
        }
        s_have_evidence = 1u;
        page = 0u;
    } else if (n == 1u) {
        page = tfw_read_u8(r);
        /* A page with no evidence behind it, refused as attest.c does. */
        if (!s_have_evidence) {
            return TFW_ERR_BAD_ARGC;
        }
    } else {
        return TFW_ERR_BAD_ARGC;
    }

    /* Wide, then bounded, then narrowed (attest.c: page 6 wraps a byte). */
    off = (uint16_t)((uint16_t)page * (uint16_t)TFW_ATTEST_PAGE);
    if (off >= (uint16_t)TFW_ATTEST_LEN) {
        return TFW_ERR_RANGE;
    }
    len = (uint8_t)(TFW_ATTEST_LEN - off);
    if (len > TFW_ATTEST_PAGE) {
        len = TFW_ATTEST_PAGE;
    }
    tfw_write_u8(w, page);
    tfw_write_u8(w, (uint8_t)TFW_ATTEST_LEN);
    tfw_write_blob(w, &s_evidence[off], len);
    return TFW_OK;
}

tfw_status_t tfw_dice_client_cert_cmd(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t      n = tfw_reader_remaining(r);
    uint8_t      buf[TFW_ALIAS_PAGE];
    uint8_t      win[TFW_DICE_PSA_ALIAS_CERT_IN1];
    uint8_t      head[TFW_DICE_PSA_ALIAS_CERT_OUT0];
    uint8_t      page;
    uint16_t     off;
    uint16_t     total;
    uint8_t      got;
    psa_invec    in[2];
    psa_outvec   out[2];
    tfw_status_t st;

    if (n == TFW_ALIAS_NONCE_LEN) {
        const uint8_t *nonce = tfw_read_blob(r, TFW_ALIAS_NONCE_LEN);

        if (!nonce) {
            return TFW_ERR_BAD_ARGC;
        }
        memcpy(s_nonce, nonce, sizeof s_nonce);
        s_have_nonce = 0u;
        page = 0u;
    } else if (n == 1u) {
        page = tfw_read_u8(r);
        /* A page of a certificate never minted, refused as alias.c does. */
        if (!s_have_nonce) {
            return TFW_ERR_BAD_ARGC;
        }
    } else {
        return TFW_ERR_BAD_ARGC;
    }

    /* 255 * TFW_ALIAS_PAGE fits a uint16_t; the core bounds it. */
    off    = (uint16_t)((uint16_t)page * (uint16_t)TFW_ALIAS_PAGE);
    win[0] = (uint8_t)(off & 0xFFu);
    win[1] = (uint8_t)(off >> 8);
    win[2] = (uint8_t)TFW_ALIAS_PAGE;
    in[0].base  = s_nonce;
    in[0].len   = TFW_DICE_PSA_ALIAS_CERT_IN0;
    in[1].base  = win;
    in[1].len   = sizeof win;
    out[0].base = head;
    out[0].len  = sizeof head;
    out[1].base = buf;
    out[1].len  = sizeof buf;
    st = call(TFW_DICE_PSA_ALIAS_CERT, in, 2u, out, 2u);
    if (st != TFW_OK) {
        return st;
    }
    /* The header is read only once the partition has written all of it. */
    if (out[0].len != sizeof head) {
        return TFW_ERR_CRYPTO;
    }
    total = (uint16_t)((uint16_t)head[0] | (uint16_t)((uint16_t)head[1] << 8));
    got   = head[2];
    if (got > TFW_ALIAS_PAGE || out[1].len != got) {
        return TFW_ERR_CRYPTO;
    }
    s_have_nonce = 1u;

    tfw_write_u8(w, page);
    tfw_write_u16(w, total);
    tfw_write_blob(w, buf, got);
    return TFW_OK;
}

tfw_status_t tfw_dice_client_csr_cmd(tfw_reader_t *r, tfw_writer_t *w)
{
    const uint8_t *nonce;
    uint8_t        sig[TFW_DICE_PSA_CSR_OUT0];
    psa_invec      in[1];
    psa_outvec     out[1];
    tfw_status_t   st;

    if (tfw_reader_remaining(r) != TFW_ALIAS_NONCE_LEN) {
        return TFW_ERR_BAD_ARGC;
    }
    nonce = tfw_read_blob(r, TFW_ALIAS_NONCE_LEN);
    if (!nonce) {
        return TFW_ERR_BAD_ARGC;
    }
    /* A CSR request for any nonce other than that of the certificate last
     * minted is refused, as csr.c refuses it: the request's 273 claim is that
     * certificate's. */
    if (!s_have_nonce || memcmp(nonce, s_nonce, sizeof s_nonce) != 0) {
        return TFW_ERR_BAD_ARGC;
    }
    in[0].base  = nonce;
    in[0].len   = TFW_DICE_PSA_CSR_IN0;
    out[0].base = sig;
    out[0].len  = sizeof sig;
    st = call(TFW_DICE_PSA_CSR, in, 1u, out, 1u);
    if (st != TFW_OK) {
        return st;
    }
    if (out[0].len != sizeof sig) {
        return TFW_ERR_CRYPTO;
    }
    tfw_write_blob(w, sig, (uint8_t)sizeof sig);
    return TFW_OK;
}
