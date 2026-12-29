/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The model enclave (imx95_ele_model.h). Words as imx-secure-enclave at the
 * pinned commit lays them out, PSA_COMPLIANT (src/plat/ele/ele.mk):
 *
 * - header: version 0x06 in bits 7:0, size in words 15:8, command 23:16,
 *   tag 31:24, 0x17 a command's and 0xE1 a response's (sab_msg_def.h struct
 *   sab_mu_hdr, MESSAGING_VERSION_6, ELE_CMD_TAG, ELE_RESP_TAG);
 * - status: 0xD6 success, 0x29 failure, the rating in bits 15:8; rating 0x07
 *   an unknown handle (GET_STATUS_CODE, GET_RATING_CODE, include/common/err.h);
 * - a request longer than four words ends in the XOR of the words before it
 *   (src/plat/ele/ele_utils.c);
 * - session 0x10/0x11 (sab_session.h), key store 0x30/0x31
 *   (sab_key_store.h), key management 0x40/0x41 (sab_key_management.h),
 *   KEY_GENERATE 0x42 (sab_key_generate.h), signature generation 0x70/0x71
 *   and SIGNATURE_GENERATE 0x72 (sab_sign_gen.h), PUB_KEY_RECOVERY 0x32
 *   (sab_key_recovery.h), signature verification 0x80/0x81 and
 *   SIGNATURE_VERIFY 0x82 (sab_verify_sign.h); NIST P-256 key type 0x7112,
 *   public key type 0x4112, ECDSA
 *   with SHA-256 0x06000609, verification status 0x5A3CC3A5 passed and
 *   0x2B4DD4B2 failed (hsm_key.h, hsm_common_def.h, hsm_verify_sign.h).
 * - the MAC service 0x50/0x51 and the one-go MAC 0x52 (sab_mac.h), its
 *   generation flag bit 0 (include/common/mac.h); HMAC key type 0x1100, the
 *   sign message usage bit 10, HMAC-SHA256 0x03800009 (hsm_key.h,
 *   hsm_common_def.h).
 *
 * Handles are the model's own numbers. Which rating a malformed request gets
 * is not in the pin; the model answers rating 0.
 */
#include "imx95_ele_model.h"

#include <string.h>

#include "sha256.h"
#include "uECC.h"

#define VER     0x06u
#define TAG_CMD 0x17u
#define TAG_RSP 0xE1u
#define OK      0xD6u
#define FAIL    0x29u
#define R_HANDLE 0x07u

#define C_SESSION_OPEN   0x10u
#define C_SESSION_CLOSE  0x11u
#define C_STORE_OPEN     0x30u
#define C_STORE_CLOSE    0x31u
#define C_EXPORT         0x32u
#define C_MGMT_OPEN      0x40u
#define C_MGMT_CLOSE     0x41u
#define C_GENERATE       0x42u
#define C_MAC_OPEN       0x50u
#define C_MAC_CLOSE      0x51u
#define C_MAC            0x52u
#define C_SGEN_OPEN      0x70u
#define C_SGEN_CLOSE     0x71u
#define C_SIGN           0x72u
#define C_SVER_OPEN      0x80u
#define C_SVER_CLOSE     0x81u
#define C_VERIFY         0x82u
#define C_RANDOM         0xCDu   /* SAB_RNG_GET_RANDOM, src/common/include/sab_msg_def.h */

#define KEY_TYPE_NIST    0x7112u
#define PUB_TYPE_NIST    0x4112u
#define KEY_BITS         256u
#define ES256            0x06000609u
#define KEY_TYPE_HMAC    0x1100u
#define USE_SIGN_MSG     (1u << 10)
#define HS256            0x03800009u
#define MAC_GENERATE     1u
#define PASSED           0x5A3CC3A5u
#define FAILED           0x2B4DD4B2u

/* the model's handles */
#define H_SESSION 0x5E550001u
#define H_STORE   0x5701E001u
#define H_MGMT    0x4D670001u
#define H_SGEN    0x56E40001u
#define H_SVER    0x5FE70001u
#define H_MAC     0x3AC00001u
#define KEY_FIRST 0x00010001u
#define KEY_MAC   0x00010002u

struct region {
    uint32_t addr, len;
    uint8_t *host;
};

static struct tfw_imx95_ele_model st;
static struct region regions[TFW_IMX95_ELE_MODEL_REGIONS];
static uint64_t rng_state;

/* xorshift64*: the model's TRNG, the same stream after each reset */
static uint8_t rng_byte(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return (uint8_t)((rng_state * 0x2545F4914F6CDD1DULL) >> 56);
}

static int model_rng(uint8_t *dest, unsigned size)
{
    unsigned i;

    for (i = 0u; i < size; i++) {
        dest[i] = rng_byte();
    }
    return 1;
}

void tfw_imx95_ele_model_reset(void)
{
    memset(&st, 0, sizeof st);
    memset(regions, 0, sizeof regions);
    rng_state = 0x9E3779B97F4A7C15ULL;
    uECC_set_rng(model_rng);
}

int tfw_imx95_ele_model_map(uint32_t addr, void *host, uint32_t len)
{
    uint32_t i;

    for (i = 0u; i < TFW_IMX95_ELE_MODEL_REGIONS; i++) {
        if (regions[i].host == NULL) {
            regions[i].addr = addr;
            regions[i].len  = len;
            regions[i].host = host;
            return 0;
        }
    }
    return -1;
}

const struct tfw_imx95_ele_model *tfw_imx95_ele_model_get(void)
{
    return &st;
}

/* The host memory behind [addr, addr + len), or NULL: the DMA would fault. */
static uint8_t *dma(uint32_t addr, uint32_t len)
{
    uint32_t i;

    for (i = 0u; i < TFW_IMX95_ELE_MODEL_REGIONS; i++) {
        const struct region *r = &regions[i];

        if (r->host != NULL && addr >= r->addr && len <= r->len &&
            addr - r->addr <= r->len - len) {
            return r->host + (addr - r->addr);
        }
    }
    return NULL;
}

static void answer(struct tfw_imx95_model *m, uint32_t cmd, uint32_t words, const uint32_t *w)
{
    uint32_t i;

    m->ele.rsp[0] = (TAG_RSP << 24) | (cmd << 16) | (words << 8) | VER;
    for (i = 1u; i < words; i++) {
        m->ele.rsp[i] = w[i - 1u];
    }
    m->ele.rsp_len = words;
    m->ele.rsp_pos = 0u;
}

static void ok(struct tfw_imx95_model *m, uint32_t cmd, uint32_t words, uint32_t a, uint32_t b)
{
    const uint32_t w[3] = { OK, a, b };

    st.answered++;
    answer(m, cmd, words, w);
}

/* The response's size in words for `cmd`: the header, the status and what
 * each structure's response adds. 2 for a command the model does not know. */
static uint32_t rsp_words(uint32_t cmd)
{
    switch (cmd) {
    case C_SESSION_OPEN: case C_STORE_OPEN: case C_MGMT_OPEN: case C_SGEN_OPEN:
    case C_SVER_OPEN: case C_SIGN: case C_EXPORT: case C_VERIFY: case C_MAC_OPEN:
        return 3u;
    case C_GENERATE: case C_MAC:
        return 4u;
    default:
        return 2u;
    }
}

/* The failure status with `rating`, the response's other words zero. */
static void fail(struct tfw_imx95_model *m, uint32_t cmd, uint32_t rating)
{
    const uint32_t w[3] = { (rating << 8) | FAIL, 0u, 0u };

    st.refused++;
    answer(m, cmd, rsp_words(cmd), w);
}

static void open_svc(struct tfw_imx95_model *m, uint32_t cmd, uint32_t parent, uint32_t *h,
                     uint32_t value)
{
    if (parent == 0u || m->ele.req[1] != parent) {
        fail(m, cmd, R_HANDLE);
        return;
    }
    *h = value;
    ok(m, cmd, 3u, value, 0u);
}

static void close_svc(struct tfw_imx95_model *m, uint32_t cmd, uint32_t *h)
{
    if (*h == 0u || m->ele.req[1] != *h) {
        fail(m, cmd, R_HANDLE);
        return;
    }
    *h = 0u;
    ok(m, cmd, 2u, 0u, 0u);
}

/* KEY_GENERATE for an HMAC key: 256 bits, volatile, for signing messages with
 * HMAC-SHA256, and no public key to write. */
static void generate_hmac(struct tfw_imx95_model *m)
{
    const uint32_t *q = m->ele.req;

    if ((q[4] >> 16) != KEY_BITS || q[5] != 0u || (q[3] & 0xFFFFu) != 0u || q[10] != 0u ||
        q[7] != HS256) {
        fail(m, C_GENERATE, 0u);
        return;
    }
    (void)model_rng(st.mac_key, sizeof st.mac_key);
    st.mac_usage  = q[6];
    st.mac_key_id = (q[2] != 0u) ? q[2] : KEY_MAC;
    ok(m, C_GENERATE, 4u, st.mac_key_id, 0u);
}

/* KEY_GENERATE: w[1] the service, w[2] the id asked, w[3] the public key
 * buffer's size (15:0), w[4] key type (15:0) and bits (31:16), w[5] the
 * lifetime, w[6] the usage, w[7] the permitted algorithm, w[10] the public
 * key buffer. Response: the id, then the public key size (15:0). */
static void generate(struct tfw_imx95_model *m)
{
    const uint32_t *q = m->ele.req;
    uint8_t *out;

    if (st.mgmt == 0u || q[1] != st.mgmt) {
        fail(m, C_GENERATE, R_HANDLE);
        return;
    }
    if ((q[4] & 0xFFFFu) == KEY_TYPE_HMAC) {
        generate_hmac(m);
        return;
    }
    out = dma(q[10], 64u);
    if ((q[4] & 0xFFFFu) != KEY_TYPE_NIST || (q[4] >> 16) != KEY_BITS || q[5] != 0u ||
        (q[3] & 0xFFFFu) < 64u || out == NULL ||
        !uECC_make_key(st.pub, st.priv, uECC_secp256r1())) {
        fail(m, C_GENERATE, 0u);
        return;
    }
    st.key_id = (q[2] != 0u) ? q[2] : KEY_FIRST;
    memcpy(out, st.pub, sizeof st.pub);
    ok(m, C_GENERATE, 4u, st.key_id, 64u);
}

/* SIGNATURE_GENERATE: w[1] the service, w[2] the key, w[3] the digest, w[4]
 * the signature buffer, w[5] the digest's size, w[6] the buffer's size
 * (15:0), w[7] the scheme. Response: the signature's size (15:0). */
static void sign(struct tfw_imx95_model *m)
{
    const uint32_t *q = m->ele.req;
    const uint8_t *digest;
    uint8_t *sig;

    if (st.sgen == 0u || q[1] != st.sgen) {
        fail(m, C_SIGN, R_HANDLE);
        return;
    }
    digest = dma(q[3], 32u);
    sig    = dma(q[4], 64u);
    if (st.key_id == 0u || q[2] != st.key_id || q[5] != 32u || (q[6] & 0xFFFFu) < 64u ||
        q[7] != ES256 || digest == NULL || sig == NULL ||
        !uECC_sign(st.priv, digest, 32u, sig, uECC_secp256r1())) {
        fail(m, C_SIGN, 0u);
        return;
    }
    ok(m, C_SIGN, 3u, 64u, 0u);
}

void tfw_imx95_ele_model_hmac(const uint8_t *key, uint8_t key_len, const uint8_t *data,
                              uint16_t len, uint8_t out[32])
{
    tfw_hmac_sha256(key, key_len, data, len, out);
}

/* The one-go MAC: w[1] the service, w[2] the key, w[3] the message, w[4] the
 * MAC buffer, w[5] the message's size, w[6] the buffer's size (15:0) and the
 * flags (31:16), w[7] the algorithm, w[8] a plaintext key's size and type,
 * w[9] and w[10] a context, w[11] reserved. Response: the verification
 * status, 0 for a generation, and the MAC's size (15:0). */
static void mac(struct tfw_imx95_model *m)
{
    static const uint8_t none[1];
    const uint32_t *q = m->ele.req;
    const uint8_t *data;
    uint8_t *out;

    if (st.mac == 0u || q[1] != st.mac) {
        fail(m, C_MAC, R_HANDLE);
        return;
    }
    data = (q[5] == 0u) ? none : dma(q[3], q[5]);
    out  = dma(q[4], 32u);
    if (m->ele.req_len != 13u || st.mac_key_id == 0u || q[2] != st.mac_key_id ||
        (st.mac_usage & USE_SIGN_MSG) == 0u || q[5] > 0xFFFFu || (q[6] & 0xFFFFu) < 32u ||
        (q[6] >> 16) != MAC_GENERATE || q[7] != HS256 ||
        (q[8] | q[9] | q[10] | q[11]) != 0u || data == NULL || out == NULL) {
        fail(m, C_MAC, 0u);
        return;
    }
    tfw_imx95_ele_model_hmac(st.mac_key, (uint8_t)sizeof st.mac_key, data, (uint16_t)q[5], out);
    ok(m, C_MAC, 4u, 0u, 32u);
}

/* PUB_KEY_RECOVERY: w[1] the key store, w[2] the key, w[4] the buffer, w[5]
 * its size. Response: the key's size (15:0). The HMAC key has no public half,
 * and its id is refused. */
static void export_key(struct tfw_imx95_model *m)
{
    const uint32_t *q = m->ele.req;
    uint8_t *out;

    if (st.store == 0u || q[1] != st.store) {
        fail(m, C_EXPORT, R_HANDLE);
        return;
    }
    out = dma(q[4], 64u);
    if (st.key_id == 0u || q[2] != st.key_id || (q[5] & 0xFFFFu) < 64u || out == NULL) {
        fail(m, C_EXPORT, 0u);
        return;
    }
    memcpy(out, st.pub, sizeof st.pub);
    ok(m, C_EXPORT, 3u, 64u, 0u);
}

/* GET_RANDOM (src/common/sab_msg/include/sab_rng.h): header, reserved and
 * flags, the output address and the size, four words and no CRC word. The
 * bytes go to the output address from the model's RNG; the response is the
 * header and the status. The wire carries no session handle. */
static void random_bytes(struct tfw_imx95_model *m)
{
    const uint32_t *q = m->ele.req;
    uint8_t *out;

    out = (m->ele.req_len == 4u && q[3] != 0u) ? dma(q[2], q[3]) : NULL;
    if (out == NULL) {
        fail(m, C_RANDOM, 0u);
        return;
    }
    (void)model_rng(out, q[3]);
    st.random_bytes += q[3];
    ok(m, C_RANDOM, 2u, 0u, 0u);
}

/* SIGNATURE_VERIFY: w[1] the service, w[2] the key, w[3] the digest, w[4] the
 * signature, w[5] the digest's size, w[6] the signature's (15:0) and the key's
 * (31:16) sizes, w[7] the bits (15:0) and public key type (31:16), w[9] the
 * scheme. Response: the verification status. */
static void verify(struct tfw_imx95_model *m)
{
    const uint32_t *q = m->ele.req;
    const uint8_t *key, *digest, *sig;
    uint32_t verdict;

    if (st.sver == 0u || q[1] != st.sver) {
        fail(m, C_VERIFY, R_HANDLE);
        return;
    }
    key    = dma(q[2], 64u);
    digest = dma(q[3], 32u);
    sig    = dma(q[4], 64u);
    if (q[5] != 32u || q[6] != (64u | (64u << 16)) || q[7] != (KEY_BITS | (PUB_TYPE_NIST << 16)) ||
        q[9] != ES256 || key == NULL || digest == NULL || sig == NULL) {
        fail(m, C_VERIFY, 0u);
        return;
    }
    verdict = uECC_verify(key, digest, 32u, sig, uECC_secp256r1()) ? PASSED : FAILED;
    ok(m, C_VERIFY, 3u, verdict, 0u);
}

static int well_formed(const struct tfw_imx95_model *m)
{
    const uint32_t *q = m->ele.req;
    const uint32_t size = (q[0] >> 8) & 0xFFu;
    uint32_t k, crc = 0u;

    if ((q[0] & 0xFFu) != VER || (q[0] >> 24) != TAG_CMD || size != m->ele.req_len || size < 1u) {
        return 0;
    }
    if (size > 4u) {
        for (k = 0u; k < size - 1u; k++) {
            crc ^= q[k];
        }
        if (crc != q[size - 1u]) {
            return 0;
        }
    }
    return 1;
}

void tfw_imx95_ele_model_answer(struct tfw_imx95_model *m)
{
    const uint32_t cmd = (m->ele.req[0] >> 16) & 0xFFu;

    memcpy(st.last, m->ele.req, sizeof st.last);
    st.last_len = m->ele.req_len;
    if (!well_formed(m)) {
        fail(m, cmd, 0u);
    } else {
        switch (cmd) {
        case C_SESSION_OPEN:
            if (st.session != 0u) {
                fail(m, cmd, 0u);
            } else {
                st.session = H_SESSION;
                ok(m, cmd, 3u, H_SESSION, 0u);
            }
            break;
        case C_SESSION_CLOSE: close_svc(m, cmd, &st.session); break;
        case C_STORE_OPEN:    open_svc(m, cmd, st.session, &st.store, H_STORE); break;
        case C_STORE_CLOSE:   close_svc(m, cmd, &st.store); break;
        case C_MGMT_OPEN:     open_svc(m, cmd, st.store, &st.mgmt, H_MGMT); break;
        case C_MGMT_CLOSE:    close_svc(m, cmd, &st.mgmt); break;
        case C_SGEN_OPEN:     open_svc(m, cmd, st.store, &st.sgen, H_SGEN); break;
        case C_SGEN_CLOSE:    close_svc(m, cmd, &st.sgen); break;
        case C_SVER_OPEN:     open_svc(m, cmd, st.session, &st.sver, H_SVER); break;
        case C_SVER_CLOSE:    close_svc(m, cmd, &st.sver); break;
        case C_MAC_OPEN:      open_svc(m, cmd, st.store, &st.mac, H_MAC); break;
        case C_MAC_CLOSE:     close_svc(m, cmd, &st.mac); break;
        case C_GENERATE:      generate(m); break;
        case C_SIGN:          sign(m); break;
        case C_MAC:           mac(m); break;
        case C_EXPORT:        export_key(m); break;
        case C_VERIFY:        verify(m); break;
        case C_RANDOM:        random_bytes(m); break;
        default:              fail(m, cmd, 0u); break;
        }
    }
    m->ele.req_len = 0u;   /* the next request starts at TR0 */
}
