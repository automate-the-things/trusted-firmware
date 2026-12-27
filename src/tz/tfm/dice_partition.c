/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's message dispatch (#608 slice 4): one PSA service whose
 * message types and vector sizes are include/tfw/dice_psa.h's, over the DICE
 * core (src/tz/dice_core.h).
 *
 * Every message is checked whole before anything is read or written: a type
 * not in the table is PSA_ERROR_NOT_SUPPORTED (the signing-oracle guard of
 * the plan's risks: no unlisted type reaches the core), a wrong in-vector
 * count or size, or an out-vector past the listed ones, is
 * PSA_ERROR_INVALID_ARGUMENT, and an out-vector smaller than its size is
 * PSA_ERROR_BUFFER_TOO_SMALL. The in-vectors are copied once into secure
 * buffers with psa_read (TF-M checks the caller's memory there), so the core
 * only ever sees secure buffers. The core's status is the reply; out-vectors
 * are written only when it is TFW_OK, and every buffer is zeroed on the way
 * out.
 */
#include <string.h>
#include "psa/service.h"
#include "tfw/dice_psa.h"
#include "tfw/protocol.h"
#include "dice_partition.h"
#include "../dice_core.h"
#include "../../core/secure_zero.h"

_Static_assert(TFW_DICE_PSA_DEVICEID_PUB_OUT0 == TFW_DICE_KEY_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_ALIAS_PUB_OUT0 == TFW_DICE_KEY_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_ALIAS_SIGN_IN0 == TFW_DICE_DIGEST_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_ALIAS_SIGN_OUT0 == TFW_DICE_SIG_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_ALIAS_CERT_IN0 == TFW_DICE_NONCE_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_PAGE_MAX == TFW_DICE_PAGE_MAX, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_ATTEST_IN0 == TFW_ATTEST_NONCE_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_ATTEST_OUT0 == TFW_ATTEST_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_CSR_IN0 == TFW_DICE_NONCE_LEN, "dice_psa.h");
_Static_assert(TFW_DICE_PSA_CSR_OUT0 == TFW_DICE_SIG_LEN, "dice_psa.h");

/* One message type's vectors: n_in in-vectors of exactly in[i] bytes, n_out
 * out-vectors of at least out[i] bytes. */
typedef struct {
    int32_t  type;
    uint8_t  n_in;
    uint8_t  n_out;
    uint16_t in[2];
    uint16_t out[2];
} shape_t;

/* The whole message set. ALIAS_CERT's page (out1) is at least the cap its
 * in1 asks for, checked once in1 is read. */
static const shape_t SHAPES[] = {
    { TFW_DICE_PSA_DEVICEID_PUB, 0u, 1u, { 0u, 0u },
      { TFW_DICE_PSA_DEVICEID_PUB_OUT0, 0u } },
    { TFW_DICE_PSA_ALIAS_PUB, 0u, 1u, { 0u, 0u },
      { TFW_DICE_PSA_ALIAS_PUB_OUT0, 0u } },
    { TFW_DICE_PSA_ALIAS_SIGN, 1u, 1u, { TFW_DICE_PSA_ALIAS_SIGN_IN0, 0u },
      { TFW_DICE_PSA_ALIAS_SIGN_OUT0, 0u } },
    { TFW_DICE_PSA_ALIAS_CERT, 2u, 2u,
      { TFW_DICE_PSA_ALIAS_CERT_IN0, TFW_DICE_PSA_ALIAS_CERT_IN1 },
      { TFW_DICE_PSA_ALIAS_CERT_OUT0, 0u } },
    { TFW_DICE_PSA_ATTEST, 1u, 1u, { TFW_DICE_PSA_ATTEST_IN0, 0u },
      { TFW_DICE_PSA_ATTEST_OUT0, 0u } },
    { TFW_DICE_PSA_CSR, 1u, 1u, { TFW_DICE_PSA_CSR_IN0, 0u },
      { TFW_DICE_PSA_CSR_OUT0, 0u } },
};

static const shape_t *shape_of(int32_t type)
{
    size_t i;

    for (i = 0u; i < sizeof SHAPES / sizeof SHAPES[0]; i++) {
        if (SHAPES[i].type == type) {
            return &SHAPES[i];
        }
    }
    return NULL;
}

static psa_status_t check(const psa_msg_t *msg, const shape_t *s)
{
    uint32_t i;

    for (i = 0u; i < PSA_MAX_IOVEC; i++) {
        size_t want = i < s->n_in ? s->in[i] : 0u;

        if (msg->in_size[i] != want) {
            return PSA_ERROR_INVALID_ARGUMENT;
        }
        if (i >= s->n_out && msg->out_size[i] != 0u) {
            return PSA_ERROR_INVALID_ARGUMENT;
        }
    }
    for (i = 0u; i < s->n_out; i++) {
        if (msg->out_size[i] < s->out[i]) {
            return PSA_ERROR_BUFFER_TOO_SMALL;
        }
    }
    return PSA_SUCCESS;
}

/* The secure copies of one message's vectors. */
typedef struct {
    uint8_t in0[TFW_DICE_NONCE_LEN];
    uint8_t in1[TFW_DICE_PSA_ALIAS_CERT_IN1];
    uint8_t out0[TFW_ATTEST_LEN];
    uint8_t page[TFW_DICE_PAGE_MAX];
} bufs_t;

static int read_in(const psa_msg_t *msg, const shape_t *s, bufs_t *b)
{
    if (s->n_in > 0u &&
        psa_read(msg->handle, 0u, b->in0, s->in[0]) != s->in[0]) {
        return 0;
    }
    if (s->n_in > 1u &&
        psa_read(msg->handle, 1u, b->in1, s->in[1]) != s->in[1]) {
        return 0;
    }
    return 1;
}

static psa_status_t answer(const psa_msg_t *msg, const shape_t *s, bufs_t *b)
{
    tfw_status_t st;
    uint16_t     total = 0u;
    uint8_t      got   = 0u;
    uint8_t      cap;

    switch (s->type) {
    case TFW_DICE_PSA_DEVICEID_PUB:
        st = tfw_dice_core_deviceid_pub(b->out0);
        break;
    case TFW_DICE_PSA_ALIAS_PUB:
        st = tfw_dice_core_alias_pub(b->out0);
        break;
    case TFW_DICE_PSA_ALIAS_SIGN:
        st = tfw_dice_core_alias_sign(b->in0, b->out0);
        break;
    case TFW_DICE_PSA_ALIAS_CERT:
        cap = b->in1[2];
        if (msg->out_size[1] < cap) {
            return PSA_ERROR_BUFFER_TOO_SMALL;
        }
        st = tfw_dice_core_alias_cert(b->in0,
                                      (uint16_t)(b->in1[0] | (b->in1[1] << 8)),
                                      b->page, cap, &total, &got);
        if (st == TFW_OK) {
            b->out0[0] = (uint8_t)(total & 0xFFu);
            b->out0[1] = (uint8_t)(total >> 8);
            b->out0[2] = got;
            psa_write(msg->handle, 0u, b->out0, TFW_DICE_PSA_ALIAS_CERT_OUT0);
            psa_write(msg->handle, 1u, b->page, got);
        }
        return (psa_status_t)st;
    case TFW_DICE_PSA_ATTEST:
        st = tfw_dice_core_attest(b->in0, tfw_dice_partition_boot(),
                                  tfw_dice_partition_uptime_ms(), b->out0);
        break;
    case TFW_DICE_PSA_CSR:
        st = tfw_dice_core_csr(b->in0, b->out0);
        break;
    default:  /* not reached: shape_of admits only the cases above */
        return PSA_ERROR_NOT_SUPPORTED;
    }
    if (st == TFW_OK) {
        psa_write(msg->handle, 0u, b->out0, s->out[0]);
    }
    return (psa_status_t)st;
}

psa_status_t tfw_dice_partition_dispatch(const psa_msg_t *msg)
{
    const shape_t *s = shape_of(msg->type);
    bufs_t         b;
    psa_status_t   st;

    if (s == NULL) {
        return PSA_ERROR_NOT_SUPPORTED;
    }
    st = check(msg, s);
    if (st != PSA_SUCCESS) {
        return st;
    }
    memset(&b, 0, sizeof b);
    st = read_in(msg, s, &b) ? answer(msg, s, &b) : PSA_ERROR_INVALID_ARGUMENT;
    tfw_secure_zero(&b, sizeof b);
    if (st == (psa_status_t)TFW_ERR_NOT_PROVISIONED) {
        tfw_status_t init = tfw_dice_partition_init_status();

        if (init != TFW_OK && init != TFW_ERR_NOT_PROVISIONED) {
            st = (psa_status_t)TFW_ERR_CRYPTO;  /* the init failed */
        }
    }
    return st;
}

void tfw_dice_partition_serve(psa_signal_t signal)
{
    psa_msg_t msg;

    if (psa_get(signal, &msg) != PSA_SUCCESS) {
        return;
    }
    psa_reply(msg.handle, tfw_dice_partition_dispatch(&msg));
}
